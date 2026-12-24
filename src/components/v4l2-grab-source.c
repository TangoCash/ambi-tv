/* ambi-tv: a flexible ambilight clone for embedded linux
 *  Copyright (C) 2013 Georg Kaindl
 *
 *  This file is part of ambi-tv.
 *
 *  ambi-tv is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  ambi-tv is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with ambi-tv.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
#include <getopt.h>
#include <inttypes.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/mman.h>
#include <sys/ioctl.h>

#include <linux/videodev2.h>

#include "../video-fmt.h"
#include "../log.h"
#include "v4l2-grab-source.h"

#define LOGNAME               "v4l2-grab: "

#define DEFAULT_DEV_NAME      "/dev/video0"
#define DEFAULT_NUM_BUFFERS   4

#define MAX_VIDEO_DEVICES     64
#define MAX_TIMEOUTS          5		// seconds without a frame until the device is opened again
#define MAX_READ_ERRORS       50
#define RECONNECT_MILLIS      500
#define PATIENT_ATTEMPTS      20		// so long only the same grabber is accepted again

struct v4l2_grab
{
	struct ambitv_source_component *source_component;
	char *dev_name;
	int req_buffers;
	int crop[4];   // top, right, bottom, left
	int auto_crop_luminance;
	struct ambitv_pillarbox_state pillarbox;

	int fd;

	// the device in use, to find it again when it comes back with another number
	char *cur_dev_name;
	char card[33], bus_info[33];
	int timeouts, read_errors, attempts;

	unsigned num_buffers;
	void *buffers;
	int width, height, bytesperline, format;
	enum ambitv_video_format fmt;
};

struct vid_buffer
{
	void *start;
	size_t length;
};

static int xioctl(int fh, int request, void *arg)
{
	int r;

	do
	{
		r = ioctl(fh, request, arg);
	}
	while (-1 == r && EINTR == errno);

	return r;
}

// name, bus and usability of a video device, without using it any further
static int ambitv_v4l2_grab_probe(const char *path, char *card, char *bus_info)
{
	struct v4l2_capability cap;
	struct stat st;
	unsigned int caps;
	int fd, ret;

	if (stat(path, &st) < 0 || !S_ISCHR(st.st_mode))
		return -1;

	fd = open(path, O_RDWR | O_NONBLOCK, 0);
	if (fd < 0)
		return -1;

	memset(&cap, 0, sizeof(cap));
	ret = xioctl(fd, VIDIOC_QUERYCAP, &cap);
	close(fd);
	if (ret < 0)
		return -1;

	caps = cap.capabilities;
#ifdef V4L2_CAP_DEVICE_CAPS
	// newer kernels have a second device for metadata with the same name
	if (caps & V4L2_CAP_DEVICE_CAPS)
		caps = cap.device_caps;
#endif
	if (!(caps & V4L2_CAP_VIDEO_CAPTURE) || !(caps & V4L2_CAP_STREAMING))
		return -1;

	snprintf(card, 33, "%.32s", (const char *) cap.card);
	snprintf(bus_info, 33, "%.32s", (const char *) cap.bus_info);

	return 0;
}

/* The kernel gives a grabber that lost its usb connection a new number if the old one is
 * still in use. So look for the same grabber first, preferably at the same usb port. Only
 * if it stays away, another one is used: the configured device or any other usb grabber. */
static int ambitv_v4l2_grab_find_device(struct v4l2_grab *grabber, char *path, size_t size)
{
	char card[33], bus_info[33], candidate[32];
	int i, rank, best = 0;
	int any = !*grabber->card || grabber->attempts >= PATIENT_ATTEMPTS;

	// -1 is the configured device, which may also be a link like /dev/v4l/by-id/...
	for (i = -1; i < MAX_VIDEO_DEVICES && best < 4; i++)
	{
		const char *name = grabber->dev_name;

		if (i >= 0)
		{
			snprintf(candidate, sizeof(candidate), "/dev/video%d", i);
			name = candidate;
		}

		if (ambitv_v4l2_grab_probe(name, card, bus_info) < 0)
			continue;

		if (*grabber->card && 0 == strcmp(card, grabber->card))
			rank = (0 == strcmp(bus_info, grabber->bus_info)) ? 4 : 3;
		else if (any && i < 0)
			rank = 2;
		else if (any && 0 == strncmp(bus_info, "usb-", 4))
			rank = 1;	// not the codecs of a raspberry, they are capture devices, too
		else
			continue;

		if (rank > best)
		{
			best = rank;
			snprintf(path, size, "%s", name);
		}
	}

	return best ? 0 : -1;
}

static int ambitv_v4l2_grab_open_device(struct v4l2_grab *grabber)
{
	char path[256];

	if (ambitv_v4l2_grab_find_device(grabber, path, sizeof(path)) < 0)
		return -ENODEV;

	if (NULL == grabber->cur_dev_name || 0 != strcmp(path, grabber->cur_dev_name))
	{
		free(grabber->cur_dev_name);
		grabber->cur_dev_name = strdup(path);
		if (NULL == grabber->cur_dev_name)
			return -ENOMEM;
	}

	grabber->fd = open(path, O_RDWR | O_NONBLOCK, 0);

	return (grabber->fd < 0) ? -errno : 0;
}

static int ambitv_v4l2_grab_close_device(struct v4l2_grab *grabber)
{
	int ret = 0;

	if (grabber->fd >= 0)
		ret = close(grabber->fd);

	grabber->fd = -1;

	return ret;
}

static void ambitv_v4l2_grab_free_buffers(struct v4l2_grab *grabber)
{
	if (NULL != grabber->buffers)
	{
		free(grabber->buffers);
		grabber->buffers = NULL;
	}
}

static int ambitv_v4l2_grab_init_mmap(struct v4l2_grab *grabber)
{
	int ret;
	struct v4l2_requestbuffers req;

	memset(&req, 0, sizeof(req));

	req.count = grabber->req_buffers;
	req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	req.memory = V4L2_MEMORY_MMAP;

	ret = xioctl(grabber->fd, VIDIOC_REQBUFS, &req);
	if (ret < 0)
	{
		ambitv_log(ambitv_log_error, LOGNAME "failed to set up memory mapping for '%s'.\n", grabber->cur_dev_name);
		return -ENODEV;
	}

	if (req.count < 2)
	{
		ambitv_log(ambitv_log_error, LOGNAME "insufficient buffer memory for '%s'.\n", grabber->cur_dev_name);
		return -ENOMEM;
	}

	grabber->buffers = calloc(req.count, sizeof(struct vid_buffer));
	if (NULL == grabber->buffers)
	{
		ambitv_log(ambitv_log_error, LOGNAME "failed to allocate buffer memory.\n");
		return -ENOMEM;
	}

	struct vid_buffer *buffers = (struct vid_buffer *) grabber->buffers;

	for (grabber->num_buffers = 0; grabber->num_buffers < req.count; grabber->num_buffers++)
	{
		struct v4l2_buffer buf;

		memset(&buf, 0, sizeof(buf));

		buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
		buf.memory = V4L2_MEMORY_MMAP;
		buf.index = grabber->num_buffers;

		ret = xioctl(grabber->fd, VIDIOC_QUERYBUF, &buf);
		if (ret < 0)
		{
			ambitv_log(ambitv_log_error, LOGNAME "failed to query video buffer.\n");
			return -ENODEV;
		}
		buffers[grabber->num_buffers].length = buf.length;
		buffers[grabber->num_buffers].start = mmap(NULL, buf.length,
				PROT_READ | PROT_WRITE,
				MAP_SHARED, grabber->fd, buf.m.offset);

		if (MAP_FAILED == buffers[grabber->num_buffers].start)
		{
			ambitv_log(ambitv_log_error, LOGNAME "failed to set up mmap().\n");
			return -ENODEV;
		}
	}

	return 0;
}

static int ambitv_v4l2_grab_init_device(struct v4l2_grab *grabber)
{
	int ret;
	struct v4l2_capability cap;
	struct v4l2_format vid_fmt;

	ret = xioctl(grabber->fd, VIDIOC_QUERYCAP, &cap);
	if (ret < 0)
	{
		ambitv_log(ambitv_log_error, LOGNAME "'%s' is no v4l2 device.\n", grabber->cur_dev_name);
		return ret;
	}

	if (!(cap.capabilities & V4L2_CAP_VIDEO_CAPTURE))
	{
		ambitv_log(ambitv_log_error, LOGNAME "'%s' is not a video capture device.\n", grabber->cur_dev_name);
		return -ENODEV;
	}

	if (!(cap.capabilities & V4L2_CAP_STREAMING))
	{
		ambitv_log(ambitv_log_error, LOGNAME "'%s' does not support streaming i/o.\n", grabber->cur_dev_name);
		return -ENODEV;
	}


	snprintf(grabber->card, sizeof(grabber->card), "%.32s", (const char *) cap.card);
	snprintf(grabber->bus_info, sizeof(grabber->bus_info), "%.32s", (const char *) cap.bus_info);

	memset(&vid_fmt, 0, sizeof(vid_fmt));
	vid_fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

	vid_fmt.fmt.pix.width = grabber->width;
	vid_fmt.fmt.pix.height = grabber->height;
	vid_fmt.fmt.pix.pixelformat = (grabber->format) ? V4L2_PIX_FMT_YUYV : V4L2_PIX_FMT_MJPEG;

	ret = xioctl(grabber->fd, VIDIOC_S_FMT, &vid_fmt);

	if (ret < 0)
	{
		ambitv_log(ambitv_log_error, LOGNAME "failed to set video width/height/format.\n");
		return -EINVAL;
	}
	memset(&vid_fmt, 0, sizeof(vid_fmt));
	vid_fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

	ret = xioctl(grabber->fd, VIDIOC_G_FMT, &vid_fmt);
	if (ret < 0)
	{
		ambitv_log(ambitv_log_error, LOGNAME "failed to determine video format of '%s'.\n", grabber->cur_dev_name);
		return -EINVAL;
	}

	grabber->width = vid_fmt.fmt.pix.width;
	grabber->height = vid_fmt.fmt.pix.height;
	grabber->bytesperline = vid_fmt.fmt.pix.bytesperline;
	grabber->fmt = v4l2_to_ambitv_video_format(vid_fmt.fmt.pix.pixelformat);

	ambitv_log(ambitv_log_info, LOGNAME "video format: %ux%u (%s %d bpl).\n", vid_fmt.fmt.pix.width, vid_fmt.fmt.pix.height,
		v4l2_string_from_fourcc(vid_fmt.fmt.pix.pixelformat), vid_fmt.fmt.pix.bytesperline);

	return ambitv_v4l2_grab_init_mmap(grabber);
}

static void ambitv_v4l2_grab_uninit_device(struct v4l2_grab *grabber)
{
	unsigned int i;
	struct vid_buffer *buffers = (struct vid_buffer *) grabber->buffers;

	for (i = 0; NULL != buffers && i < grabber->num_buffers; i++)
		if (munmap(buffers[i].start, buffers[i].length) < 0)
			ambitv_log(ambitv_log_error, LOGNAME "failed to unmap buffer: %d (%s).\n",
				errno, strerror(errno));

	grabber->num_buffers = 0;
	ambitv_v4l2_grab_free_buffers(grabber);
}

static int ambitv_v4l2_grab_start_streaming(struct v4l2_grab *grabber)
{
	int i, ret;
	enum v4l2_buf_type type;

	for (i = 0; i < grabber->num_buffers; i++)
	{
		struct v4l2_buffer buf;

		memset(&buf, 0, sizeof(buf));

		buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
		buf.memory = V4L2_MEMORY_MMAP;
		buf.index = i;

		ret = xioctl(grabber->fd, VIDIOC_QBUF, &buf);
		if (ret < 0)
		{
			ambitv_log(ambitv_log_error, LOGNAME "failed to enqueue a video buffer.\n");
			return -EINVAL;
		}
	}

	type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

	ret = xioctl(grabber->fd, VIDIOC_STREAMON, &type);
	if (ret < 0)
	{
		ambitv_log(ambitv_log_error, LOGNAME "failed to start video streaming: %d (%s).\n",
			errno, strerror(errno));
		return -EINVAL;
	}

	return 0;
}

static int ambitv_v4l2_grab_connect(struct v4l2_grab *grabber)
{
	int ret;

	ret = ambitv_v4l2_grab_open_device(grabber);
	if (0 == ret)
		ret = ambitv_v4l2_grab_init_device(grabber);
	if (0 == ret)
		ret = ambitv_v4l2_grab_start_streaming(grabber);

	return ret;
}

// has to work with a device that doesn't exist any more, too: everything is released in any case
static void ambitv_v4l2_grab_disconnect(struct v4l2_grab *grabber)
{
	enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

	if (grabber->fd >= 0)
		(void) xioctl(grabber->fd, VIDIOC_STREAMOFF, &type);

	ambitv_v4l2_grab_uninit_device(grabber);
	ambitv_v4l2_grab_close_device(grabber);

	grabber->timeouts = 0;
	grabber->read_errors = 0;
}

static int ambitv_v4l2_grab_read_frame(struct v4l2_grab *grabber)
{
	struct v4l2_buffer buf;
	int ret, ewidth, eheight, ebpl, auto_crop[4] =
	{ 0, 0, 0, 0 };
	unsigned char *eframe;
	struct vid_buffer *buffers = (struct vid_buffer *) grabber->buffers;

	memset(&buf, 0, sizeof(buf));

	buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	buf.memory = V4L2_MEMORY_MMAP;

	ret = xioctl(grabber->fd, VIDIOC_DQBUF, &buf);
	if (ret < 0)
	{
		switch (errno)
		{
			case EAGAIN:
				return 0;

			case EIO:
				// may happen once in a while, but not all the time
				if (++grabber->read_errors < MAX_READ_ERRORS)
				{
					usleep(1000);
					return 0;
				}
				// fall through

			default:
				ambitv_log(ambitv_log_error, LOGNAME "failed to dequeue a frame: %d (%s).\n",
					errno, strerror(errno));
				return -errno;

		}
	}

	grabber->read_errors = 0;

	// only a picture proves that it really works again
	if (grabber->source_component->waiting)
	{
		grabber->attempts = 0;
		grabber->source_component->waiting = 0;
		ambitv_log(ambitv_log_info, LOGNAME "grabber is back as '%s'.\n", grabber->cur_dev_name);
	}

	if (buf.index >= grabber->num_buffers)
	{
		ambitv_log(ambitv_log_error, LOGNAME "buffer index is out of expected range.\n");
		return -EINVAL;
	}

	if (grabber->auto_crop_luminance >= 0
		&& ambitv_video_fmt_detect_crop_for_frame(&auto_crop[0], grabber->auto_crop_luminance,
			buffers[buf.index].start, grabber->width, grabber->height, grabber->bytesperline, grabber->fmt) < 0)
		memset(auto_crop, 0, sizeof(int) * 4);

	if (grabber->auto_crop_luminance >= 0)
		ambitv_video_fmt_apply_pillarbox(&grabber->pillarbox, auto_crop, grabber->auto_crop_luminance,
			buffers[buf.index].start, grabber->width, grabber->height, grabber->bytesperline, grabber->fmt);

	// apply crop
	switch (grabber->fmt)
	{
		case ambitv_video_format_yuyv:
		{
			int cx = (grabber->crop[3] & ~1) + auto_crop[3], cy = grabber->crop[0] + auto_crop[0];

			ebpl = grabber->bytesperline ? grabber->bytesperline : 2 * grabber->width;
			eframe = buffers[buf.index].start + cy * ebpl + cx * 2;
			ewidth = grabber->width - grabber->crop[1] - grabber->crop[3] - auto_crop[1] - auto_crop[3];
			eheight = grabber->height - grabber->crop[0] - grabber->crop[2] - auto_crop[0] - auto_crop[2];
			break;
		}

		case ambitv_video_format_uyvy:
		{
			int cx = (grabber->crop[3] & ~1) + auto_crop[3], cy = grabber->crop[0] + auto_crop[0];

			ebpl     = grabber->bytesperline ? grabber->bytesperline : 2 * grabber->width;
			eframe   = buffers[buf.index].start + cy * ebpl + cx * 2;
			ewidth   = grabber->width - grabber->crop[1] - grabber->crop[3] - auto_crop[1] - auto_crop[3];
			eheight  = grabber->height - grabber->crop[0] - grabber->crop[2] - auto_crop[0] - auto_crop[2];
			break;
		}
		default:
		{
			eframe = NULL;
			ewidth = 0;
			eheight = 0;
			ebpl = 0;
			break;
		}
	}

	ambitv_source_component_distribute_to_active_processors(grabber->source_component, eframe, ewidth, eheight, ebpl,
		grabber->fmt);
	ret = xioctl(grabber->fd, VIDIOC_QBUF, &buf);
	if (ret < 0)
	{
		ambitv_log(ambitv_log_error, LOGNAME "failed to enqueue a frame: %d (%s).\n",
			errno, strerror(errno));
	}

	return ret;
}

static int ambitv_v4l2_grab_capture_loop_iteration(struct ambitv_source_component *grabber)
{
	int ret = 0;
	fd_set fds;
	struct timeval tv;

	struct v4l2_grab *grab_priv = (struct v4l2_grab *) grabber->priv;
	if (NULL == grab_priv)
		return -1;

	if (grab_priv->fd < 0)
	{
		if (ambitv_v4l2_grab_connect(grab_priv) < 0)
		{
			ambitv_v4l2_grab_disconnect(grab_priv);
			if (grab_priv->attempts < PATIENT_ATTEMPTS)
				grab_priv->attempts++;
			usleep(RECONNECT_MILLIS * 1000);
			return 0;
		}
	}

	FD_ZERO(&fds);
	FD_SET(grab_priv->fd, &fds);

	tv.tv_sec = 1;
	tv.tv_usec = 0;

	ret = select(grab_priv->fd + 1, &fds, NULL, NULL, &tv);

	if (ret < 0)
	{
		if (EINTR == errno)
			return 0;

		ambitv_log(ambitv_log_error, LOGNAME "failed to select() a frame: %d (%s).\n",
			errno, strerror(errno));
	}
	else if (0 == ret)
	{
		ambitv_log(ambitv_log_error, LOGNAME "select() timed out.\n");
		if (++grab_priv->timeouts >= MAX_TIMEOUTS)
			ret = -1;
	}
	else
	{
		grab_priv->timeouts = 0;
		ret = ambitv_v4l2_grab_read_frame(grab_priv);
	}

	if (ret < 0)
	{
		ambitv_log(ambitv_log_warn, LOGNAME "lost the grabber '%s', trying to get it back.\n",
			grab_priv->cur_dev_name);
		ambitv_v4l2_grab_disconnect(grab_priv);
		grabber->waiting = 1;
	}

	return ret;
}

int ambitv_v4l2_grab_start(struct ambitv_source_component *grabber)
{
	struct v4l2_grab *grab_priv = (struct v4l2_grab *) grabber->priv;
	if (NULL == grab_priv)
		return -1;

	if (grab_priv->fd > -1)
	{
		ambitv_log(ambitv_log_warn, LOGNAME "grabber is already running.\n");
		return -1;
	}

	grabber->waiting = 0;

	// the grabber may be missing just now, so the capture loop continues to look for it
	if (ambitv_v4l2_grab_connect(grab_priv) < 0)
	{
		ambitv_log(ambitv_log_error, LOGNAME "failed to start the grabber '%s', waiting for it.\n",
			grab_priv->dev_name);
		ambitv_v4l2_grab_disconnect(grab_priv);
		grabber->waiting = 1;
	}

	return 0;
}

int ambitv_v4l2_grab_stop(struct ambitv_source_component *grabber)
{
	struct v4l2_grab *grab_priv = (struct v4l2_grab *) grabber->priv;
	if (NULL == grab_priv)
		return -1;

	ambitv_v4l2_grab_disconnect(grab_priv);
	grabber->waiting = 0;

	return 0;
}

static int ambitv_v4l2_grab_configure(struct ambitv_source_component *grabber, int argc, char **argv)
{
	int c, ret = 0;

	struct v4l2_grab *grab_priv = (struct v4l2_grab *) grabber->priv;
	if (NULL == grab_priv)
		return -1;

	static struct option lopts[] =
	{
		{ "video-device", required_argument, 0, 'd' },
		{ "video-width", required_argument, 0, 'w' },
		{ "video-height", required_argument, 0, 'h' },
		{ "video-format", required_argument, 0, 'n' },
		{ "buffers", required_argument, 0, 'b' },
		{ "crop-top", required_argument, 0, '0' },
		{ "crop-right", required_argument, 0, '1' },
		{ "crop-bottom", required_argument, 0, '2' },
		{ "crop-left", required_argument, 0, '3' },
		{ "autocrop-luminance-threshold", required_argument, 0, 'a' },
		{ NULL, 0, 0, 0 }
	};

	while (1)
	{
		c = getopt_long(argc, argv, "", lopts, NULL);

		if (c < 0)
			break;

		switch (c)
		{
			case 'd':
			{
				if (NULL != optarg)
				{
					if (NULL != grab_priv->dev_name)
						free(grab_priv->dev_name);

					grab_priv->dev_name = strdup(optarg);
				}
				break;
			}

			case 'n':
			{
				if (NULL != optarg)
				{
					grab_priv->format = (strstr(optarg, "YUYV") != NULL);
				}
				break;
			}

			case 'b':
			{
				if (NULL != optarg)
				{
					char *eptr = NULL;
					long nbuf = strtol(optarg, &eptr, 10);

					if ('\0' == *eptr)
					{
						grab_priv->req_buffers = (int) nbuf;
					}
					else
					{
						ambitv_log(ambitv_log_error, LOGNAME "invalid argument for '%s': '%s'.\n", argv[optind - 2],
							optarg);
						return -1;
					}
				}

				break;
			}

			case '0':
			case '1':
			case '2':
			case '3':
			{
				if (NULL != optarg)
				{
					char *eptr = NULL;
					long nbuf = strtol(optarg, &eptr, 10);

					if ('\0' == *eptr && nbuf >= 0)
					{
						grab_priv->crop[c - '0'] = (int) nbuf;
					}
					else
					{
						ambitv_log(ambitv_log_error, LOGNAME "invalid argument for '%s': '%s'.\n", argv[optind - 2],
							optarg);
						return -1;
					}
				}

				break;
			}

			case 'a':
			{
				if (NULL != optarg)
				{
					char *eptr = NULL;
					long nbuf = strtol(optarg, &eptr, 10);

					if ('\0' == *eptr)
					{
						grab_priv->auto_crop_luminance = (int) nbuf;
					}
					else
					{
						ambitv_log(ambitv_log_error, LOGNAME "invalid argument for '%s': '%s'.\n", argv[optind - 2],
							optarg);
						return -1;
					}
				}

				break;
			}

			case 'w':
			{
				if (NULL != optarg)
				{
					char *eptr = NULL;
					long nbuf = strtol(optarg, &eptr, 10);

					if ('\0' == *eptr && nbuf >= 0)
					{
						grab_priv->width = (int) nbuf;
					}
					else
					{
						ambitv_log(ambitv_log_error, LOGNAME "invalid argument for '%s': '%s'.\n", argv[optind - 2],
							optarg);
						return -1;
					}
				}

				break;
			}

			case 'h':
			{
				if (NULL != optarg)
				{
					char *eptr = NULL;
					long nbuf = strtol(optarg, &eptr, 10);

					if ('\0' == *eptr && nbuf >= 0)
					{
						grab_priv->height = (int) nbuf;
					}
					else
					{
						ambitv_log(ambitv_log_error, LOGNAME "invalid argument for '%s': '%s'.\n", argv[optind - 2],
							optarg);
						return -1;
					}
				}

				break;
			}

			default:
				break;
		}
	}

	if (optind < argc)
	{
		ambitv_log(ambitv_log_error, LOGNAME "extraneous configuration argument: '%s'.\n", argv[optind]);
		ret = -1;
	}

	return ret;
}

static void ambitv_v4l2_grab_print_configuration(struct ambitv_source_component *component)
{
	struct v4l2_grab *grab_priv = (struct v4l2_grab *) component->priv;

	ambitv_log(ambitv_log_info, "\tdevice name:              %s\n"
		"\tvideo-width:              %d\n"
		"\tvideo-height:             %d\n"
		"\tvideo-format:             %s\n"
		"\tbuffers:                  %d\n"
		"\tcrop-top:                 %d\n"
		"\tcrop-right:               %d\n"
		"\tcrop-bottom:              %d\n"
		"\tcrop-left:                %d\n"
		"\tauto-crop luma threshold: %d\n", grab_priv->dev_name, grab_priv->width, grab_priv->height, (grab_priv->format) ? "YUYV" : "MJPEG", grab_priv->req_buffers, grab_priv->crop[0],
		grab_priv->crop[1], grab_priv->crop[2], grab_priv->crop[3], grab_priv->auto_crop_luminance);
}

void ambitv_v4l2_grab_free(struct ambitv_source_component *component)
{
	struct v4l2_grab *grab_priv = (struct v4l2_grab *) component->priv;

	if (NULL != grab_priv)
	{
		if (NULL != grab_priv->dev_name)
			free(grab_priv->dev_name);

		free(grab_priv->cur_dev_name);

		ambitv_v4l2_grab_uninit_device(grab_priv);
		ambitv_v4l2_grab_close_device(grab_priv);

		free(grab_priv);
		component->priv = NULL;
	}
}

struct ambitv_source_component *
ambitv_v4l2_grab_create(const char *name, int argc, char **argv)
{
	struct ambitv_source_component *grabber = ambitv_source_component_create(name);

	if (NULL != grabber)
	{
		struct v4l2_grab *grab_priv = (struct v4l2_grab *) malloc(sizeof(struct v4l2_grab));
		if (NULL == grab_priv)
			goto errReturn;

		memset(grab_priv, 0, sizeof(*grab_priv));
		grabber->priv = grab_priv;

		grab_priv->dev_name = strdup(DEFAULT_DEV_NAME);
		grab_priv->req_buffers = DEFAULT_NUM_BUFFERS;
		grab_priv->fd = -1;
		grab_priv->auto_crop_luminance = -1;

		grab_priv->source_component = grabber;

		if (ambitv_v4l2_grab_configure(grabber, argc, argv) < 0)
			goto errReturn;

		grabber->f_print_configuration = ambitv_v4l2_grab_print_configuration;
		grabber->f_start_source = ambitv_v4l2_grab_start;
		grabber->f_stop_source = ambitv_v4l2_grab_stop;
		grabber->f_run = ambitv_v4l2_grab_capture_loop_iteration;
		grabber->f_free_priv = ambitv_v4l2_grab_free;
	}

	return grabber;

errReturn: ambitv_source_component_free(grabber);

	return NULL;
}
