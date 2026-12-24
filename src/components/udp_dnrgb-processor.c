/* ambi-tv: a flexible ambilight clone for embedded linux
 *  Copyright (C) 2013 Georg Kaindl
 *  Copyright (C) 2022 TangoCash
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

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <unistd.h>
#include <string.h>
#include <getopt.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>

#include "udp_dnrgb-processor.h"

#include "../color.h"
#include "../util.h"
#include "../log.h"

#define DEFAULT_PORT     21324
#define MTU              1474
#define DNRGB_MODE       4
#define DNRGB_HEADER_LEN 4
#define POLL_TIMEOUT_MS  32

#define LOGNAME               "udp_dnrgb: "

struct ambitv_udp_dnrgb_processor
{
	int port;
	int sockfd;
	struct sockaddr_in servaddr;
};

static int ambitv_udp_dnrgb_processor_update_sink(struct ambitv_processor_component *processor,
	struct ambitv_sink_component *sink)
{
	int ret = 0;
	struct ambitv_udp_dnrgb_processor *dnrgb = (struct ambitv_udp_dnrgb_processor *) processor->priv;

	if (sink->f_num_outputs && sink->f_led_for_output && sink->f_set_output_to_rgb && dnrgb->sockfd >= 0)
	{
		struct pollfd pfd = { .fd = dnrgb->sockfd, .events = POLLIN };

		if (poll(&pfd, 1, POLL_TIMEOUT_MS) == 1)
		{
			unsigned char buffer[MTU];
			ssize_t n = recvfrom(dnrgb->sockfd, buffer, sizeof(buffer), 0, NULL, NULL);

			// anything that is not a complete DNRGB packet is ignored
			if (n >= DNRGB_HEADER_LEN && DNRGB_MODE == buffer[0])
			{
				int n_out = sink->f_num_outputs(sink);
				int first_led = (buffer[2] << 8) | buffer[3];
				int num_leds = (n - DNRGB_HEADER_LEN) / 3;
				int i;

				// the packet is ordered by strip position, the outputs by screen edge
				for (i = 0; i < n_out; i++)
				{
					int idx = sink->f_led_for_output(sink, i) - first_led;

					if (idx >= 0 && idx < num_leds)
					{
						unsigned char *rgb = &buffer[DNRGB_HEADER_LEN + 3 * idx];
						sink->f_set_output_to_rgb(sink, i, rgb[0], rgb[1], rgb[2]);
					}
				}
			}
		}
	}
	else
		ret = -1;

	if (sink->f_commit_outputs)
		sink->f_commit_outputs(sink);

	return ret;
}

static int ambitv_udp_dnrgb_processor_configure(struct ambitv_processor_component *dnrgb, int argc, char **argv)
{
	int c, ret = 0;

	struct ambitv_udp_dnrgb_processor *dnrgb_priv = (struct ambitv_udp_dnrgb_processor *) dnrgb->priv;
	if (NULL == dnrgb_priv)
		return -1;

	static struct option lopts[] =
	{
		{ "port", required_argument, 0, 'p' },
		{ NULL, 0, 0, 0 }
	};

	while (1)
	{
		c = getopt_long(argc, argv, "", lopts, NULL);

		if (c < 0)
			break;

		switch (c)
		{
			case 'p':
			{
				if (NULL != optarg)
				{
					char *eptr = NULL;
					long nbuf = strtol(optarg, &eptr, 10);

					if ('\0' == *eptr && nbuf >= 0)
					{
						dnrgb_priv->port = nbuf;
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

static void ambitv_udp_dnrgb_processor_print_configuration(struct ambitv_processor_component *component)
{
	struct ambitv_udp_dnrgb_processor *dnrgb = (struct ambitv_udp_dnrgb_processor *) component->priv;

	ambitv_log(ambitv_log_info, "\tport:  %d\n", dnrgb->port);
}

static void ambitv_udp_dnrgb_processor_free(struct ambitv_processor_component *component)
{
    struct ambitv_udp_dnrgb_processor *dnrgb = (struct ambitv_udp_dnrgb_processor *) component->priv;
    if (dnrgb->sockfd >= 0)
    {
        close(dnrgb->sockfd);
    }

	free(dnrgb);
}

struct ambitv_processor_component *
ambitv_udp_dnrgb_processor_create(const char *name, int argc, char **argv)
{
	struct ambitv_processor_component *udp_dnrgb_processor = ambitv_processor_component_create(name);

	if (NULL != udp_dnrgb_processor)
	{
		struct ambitv_udp_dnrgb_processor *priv = (struct ambitv_udp_dnrgb_processor *) malloc(
				sizeof(struct ambitv_udp_dnrgb_processor));

		udp_dnrgb_processor->priv = (void *) priv;

		priv->port = DEFAULT_PORT;
		priv->sockfd = -1;

		udp_dnrgb_processor->f_print_configuration = ambitv_udp_dnrgb_processor_print_configuration;
		//udp_dnrgb_processor->f_consume_frame = ambitv_udp_dnrgb_processor_handle_frame;
		udp_dnrgb_processor->f_update_sink = ambitv_udp_dnrgb_processor_update_sink;
		udp_dnrgb_processor->f_free_priv = ambitv_udp_dnrgb_processor_free;

		if (ambitv_udp_dnrgb_processor_configure(udp_dnrgb_processor, argc, argv) < 0)
			goto errReturn;

        // Creating socket file descriptor
        if ((priv->sockfd = socket(AF_INET, SOCK_DGRAM, 0)) < 0)
        {
            perror("socket creation failed");
            goto errReturn;
        }

        memset(&priv->servaddr, 0, sizeof(priv->servaddr));
        // Filling server information
        priv->servaddr.sin_family    = AF_INET; // IPv4
        priv->servaddr.sin_addr.s_addr = INADDR_ANY;
        priv->servaddr.sin_port = htons(priv->port);

        // Bind the socket with the server address
        if (bind(priv->sockfd, (const struct sockaddr *)&priv->servaddr, sizeof(priv->servaddr)) < 0)
        {
            perror("bind failed");
            goto errReturn;
        }
	}

	return udp_dnrgb_processor;

errReturn: ambitv_processor_component_free(udp_dnrgb_processor);
	return NULL;
}
