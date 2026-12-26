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

/* A fireplace: glowing embers at the bottom of the screen, flames that flicker upwards. */

#include <getopt.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "fire-light-processor.h"

#include "../log.h"
#include "../parse-conf.h"
#include "../util.h"

#define LOGNAME               "fire-light: "

#define DEFAULT_INTENSITY     60	// percent

struct ambitv_fire_light_processor
{
	int intensity;
	double time;
	struct timespec last;
};

// random but fixed value between 0 and 1 for a point of the grid
static float grid_value(int x, int y, int t)
{
	unsigned int h = (unsigned int) x * 374761393u + (unsigned int) y * 668265263u + (unsigned int) t * 2147483647u;

	h = (h ^ (h >> 13)) * 1274126177u;
	h ^= h >> 16;

	return (h & 0xffff) / 65535.0f;
}

static float mix(float a, float b, float f)
{
	return a + (b - a) * f;
}

// smooth noise between the values of the grid
static float noise(float x, float y, float t)
{
	int xi = (int) floorf(x), yi = (int) floorf(y), ti = (int) floorf(t), i;
	float xf = x - xi, yf = y - yi, tf = t - ti, layer[2];

	xf = xf * xf * (3 - 2 * xf);
	yf = yf * yf * (3 - 2 * yf);
	tf = tf * tf * (3 - 2 * tf);

	for (i = 0; i < 2; i++)
		layer[i] = mix(
				mix(grid_value(xi, yi, ti + i), grid_value(xi + 1, yi, ti + i), xf),
				mix(grid_value(xi, yi + 1, ti + i), grid_value(xi + 1, yi + 1, ti + i), xf), yf);

	return mix(layer[0], layer[1], tf);
}

// from dark over deep red and orange to a warm yellow
static void heat_to_rgb(float heat, int *r, int *g, int *b)
{
	static const float colors[][4] =
	{
		{ 0.00f, 12, 1, 0 },
		{ 0.35f, 130, 18, 0 },
		{ 0.70f, 255, 85, 4 },
		{ 1.00f, 255, 150, 35 }
	};
	int i = 0;
	float f;

	heat = CONSTRAIN(heat, 0.0f, 1.0f);
	while (i < 2 && heat > colors[i + 1][0])
		i++;

	f = (heat - colors[i][0]) / (colors[i + 1][0] - colors[i][0]);
	*r = (int) mix(colors[i][1], colors[i + 1][1], f);
	*g = (int) mix(colors[i][2], colors[i + 1][2], f);
	*b = (int) mix(colors[i][3], colors[i + 1][3], f);
}

static int ambitv_fire_light_processor_handle_frame(struct ambitv_processor_component *component, void *frame,
	int width, int height, int bytesperline, int fmt)
{
	struct ambitv_fire_light_processor *fire = (struct ambitv_fire_light_processor *) component->priv;

	// the web interface passes a command instead of the format, height asks for the value
	if (NULL == frame && ambitv_special_firecommand_intensity == fmt)
	{
		if (height)
			return fire->intensity;
		if (bytesperline < 0 || bytesperline > 100)
			return -1;
		fire->intensity = bytesperline;
	}
	else
	{
		struct timespec now;
		double step;

		// real time, so that the speed doesn't depend on the timer
		clock_gettime(CLOCK_MONOTONIC, &now);
		step = (now.tv_sec - fire->last.tv_sec) + (now.tv_nsec - fire->last.tv_nsec) / 1e9;
		fire->last = now;

		// after a pause it goes on where it was. The noise repeats after a while, which nobody will notice
		if (step > 0 && step < 1)
			fire->time = fmod(fire->time + step, 36000.0);
	}

	return 0;
}

static int ambitv_fire_light_processor_update_sink(struct ambitv_processor_component *processor,
	struct ambitv_sink_component *sink)
{
	struct ambitv_fire_light_processor *fire = (struct ambitv_fire_light_processor *) processor->priv;
	int i, n_out, x, y, r, g, b, ret = 0;

	if (!sink->f_num_outputs || !sink->f_map_output_to_point || !sink->f_set_output_to_rgb)
		ret = -1;
	else
	{
		float strength = fire->intensity / 100.0f, t = fire->time;
		// the whole fire gets a bit brighter and darker
		float breath = noise(0.5f, 100.5f, t * 1.3f);

		n_out = sink->f_num_outputs(sink);

		for (i = 0; i < n_out; i++)
		{
			float height, flames, heat;

			if (sink->f_map_output_to_point(sink, i, 1600, 900, &x, &y) < 0)
				continue;

			height = 1.0f - y / 900.0f;	// 0 = bottom, 1 = top
			flames = 0.65f * noise(x / 230.0f, y / 260.0f + t * 1.6f, t * 1.1f)
				+ 0.35f * noise(x / 90.0f + 50, y / 110.0f + t * 3.2f, t * 2.7f);

			// more intensity makes the flames higher and livelier
			heat = 0.60f + 0.16f * strength - height * (0.60f - 0.38f * strength)
				+ (flames - 0.5f) * (0.35f + 0.85f * strength) + (breath - 0.5f) * 0.25f * strength;

			heat_to_rgb(heat, &r, &g, &b);
			sink->f_set_output_to_rgb(sink, i, r, g, b);
		}
	}

	if (sink->f_commit_outputs)
		sink->f_commit_outputs(sink);

	return ret;
}

static int ambitv_fire_light_processor_configure(struct ambitv_fire_light_processor *fire, int argc, char **argv)
{
	int c;

	static struct option lopts[] =
	{
		{ "intensity", required_argument, 0, 'v' },
		{ NULL, 0, 0, 0 }
	};

	optind = 0;
	while ((c = getopt_long(argc, argv, "", lopts, NULL)) >= 0)
	{
		if ('v' == c)
		{
			char *eptr = NULL;
			long nbuf = strtol(optarg, &eptr, 10);

			if (optarg == eptr || *eptr || nbuf < 0 || nbuf > 100)
			{
				ambitv_log(ambitv_log_error, LOGNAME "invalid argument for '%s': '%s'.\n", argv[optind - 2], optarg);
				return -1;
			}

			fire->intensity = nbuf;
		}
	}

	if (optind < argc)
	{
		ambitv_log(ambitv_log_error, LOGNAME "extraneous configuration argument: '%s'.\n", argv[optind]);
		return -1;
	}

	return 0;
}

static void ambitv_fire_light_processor_print_configuration(struct ambitv_processor_component *component)
{
	struct ambitv_fire_light_processor *fire = (struct ambitv_fire_light_processor *) component->priv;

	ambitv_log(ambitv_log_info, "\tintensity:  %d\n", fire->intensity);
}

static void ambitv_fire_light_processor_free(struct ambitv_processor_component *component)
{
	free(component->priv);
}

struct ambitv_processor_component *
ambitv_fire_light_processor_create(const char *name, int argc, char **argv)
{
	struct ambitv_processor_component *component = ambitv_processor_component_create(name);

	if (NULL != component)
	{
		struct ambitv_fire_light_processor *priv =
			(struct ambitv_fire_light_processor *) calloc(1, sizeof(struct ambitv_fire_light_processor));

		if (NULL == priv)
			goto errReturn;

		component->priv = (void *) priv;
		priv->intensity = DEFAULT_INTENSITY;

		component->f_print_configuration = ambitv_fire_light_processor_print_configuration;
		component->f_consume_frame = ambitv_fire_light_processor_handle_frame;
		component->f_update_sink = ambitv_fire_light_processor_update_sink;
		component->f_free_priv = ambitv_fire_light_processor_free;

		if (ambitv_fire_light_processor_configure(priv, argc, argv) < 0)
			goto errReturn;
	}

	return component;

errReturn:
	ambitv_processor_component_free(component);
	return NULL;
}
