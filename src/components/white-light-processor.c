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

/* A plain white light, from candle light to daylight. */

#include <getopt.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "white-light-processor.h"

#include "../log.h"
#include "../parse-conf.h"
#include "../util.h"

#define LOGNAME               "white-light: "

#define DEFAULT_TEMPERATURE   2700	// kelvin

struct ambitv_white_light_processor
{
	int temperature;
};

static int channel(double val)
{
	return (int) (CONSTRAIN(val, 0.0, 255.0) + 0.5);
}

// approximation of the black body colors by Tanner Helland, valid from 1900 to 6600 kelvin
static void temperature_to_rgb(int kelvin, int *r, int *g, int *b)
{
	double t = kelvin / 100.0;

	*r = 255;
	*g = channel(99.4708025861 * log(t) - 161.1195681661);
	*b = (t <= 19.0) ? 0 : channel(138.5177312231 * log(t - 10.0) - 305.0447927307);
}

static int ambitv_white_light_processor_handle_frame(struct ambitv_processor_component *component, void *frame,
	int width, int height, int bytesperline, int fmt)
{
	struct ambitv_white_light_processor *white = (struct ambitv_white_light_processor *) component->priv;

	// the web interface passes a command instead of the format, height asks for the value
	if (NULL == frame && ambitv_special_whitecommand_temperature == fmt)
	{
		if (height)
			return white->temperature;
		if (bytesperline < WHITE_LIGHT_MIN_TEMPERATURE || bytesperline > WHITE_LIGHT_MAX_TEMPERATURE)
			return -1;
		white->temperature = bytesperline;
	}

	return 0;
}

static int ambitv_white_light_processor_update_sink(struct ambitv_processor_component *processor,
	struct ambitv_sink_component *sink)
{
	struct ambitv_white_light_processor *white = (struct ambitv_white_light_processor *) processor->priv;
	int i, n_out, r, g, b, ret = 0;

	if (!sink->f_num_outputs || !sink->f_map_output_to_point || !sink->f_set_output_to_rgb)
		ret = -1;
	else
	{
		temperature_to_rgb(white->temperature, &r, &g, &b);
		n_out = sink->f_num_outputs(sink);

		for (i = 0; i < n_out; i++)
			sink->f_set_output_to_rgb(sink, i, r, g, b);
	}

	if (sink->f_commit_outputs)
		sink->f_commit_outputs(sink);

	return ret;
}

static int ambitv_white_light_processor_configure(struct ambitv_white_light_processor *white, int argc, char **argv)
{
	int c;

	static struct option lopts[] =
	{
		{ "temperature", required_argument, 0, 'v' },
		{ NULL, 0, 0, 0 }
	};

	optind = 0;
	while ((c = getopt_long(argc, argv, "", lopts, NULL)) >= 0)
	{
		if ('v' == c)
		{
			char *eptr = NULL;
			long nbuf = strtol(optarg, &eptr, 10);

			if (optarg == eptr || *eptr || nbuf < WHITE_LIGHT_MIN_TEMPERATURE || nbuf > WHITE_LIGHT_MAX_TEMPERATURE)
			{
				ambitv_log(ambitv_log_error, LOGNAME "invalid argument for '%s': '%s'.\n", argv[optind - 2], optarg);
				return -1;
			}

			white->temperature = nbuf;
		}
	}

	if (optind < argc)
	{
		ambitv_log(ambitv_log_error, LOGNAME "extraneous configuration argument: '%s'.\n", argv[optind]);
		return -1;
	}

	return 0;
}

static void ambitv_white_light_processor_print_configuration(struct ambitv_processor_component *component)
{
	struct ambitv_white_light_processor *white = (struct ambitv_white_light_processor *) component->priv;

	ambitv_log(ambitv_log_info, "\ttemperature:  %d\n", white->temperature);
}

static void ambitv_white_light_processor_free(struct ambitv_processor_component *component)
{
	free(component->priv);
}

struct ambitv_processor_component *
ambitv_white_light_processor_create(const char *name, int argc, char **argv)
{
	struct ambitv_processor_component *component = ambitv_processor_component_create(name);

	if (NULL != component)
	{
		struct ambitv_white_light_processor *priv =
			(struct ambitv_white_light_processor *) calloc(1, sizeof(struct ambitv_white_light_processor));

		if (NULL == priv)
			goto errReturn;

		component->priv = (void *) priv;
		priv->temperature = DEFAULT_TEMPERATURE;

		component->f_print_configuration = ambitv_white_light_processor_print_configuration;
		component->f_consume_frame = ambitv_white_light_processor_handle_frame;
		component->f_update_sink = ambitv_white_light_processor_update_sink;
		component->f_free_priv = ambitv_white_light_processor_free;

		if (ambitv_white_light_processor_configure(priv, argc, argv) < 0)
			goto errReturn;
	}

	return component;

errReturn:
	ambitv_processor_component_free(component);
	return NULL;
}
