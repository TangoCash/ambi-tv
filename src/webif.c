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

/* Network control. There are three kinds of requests, all of them on every port:
 *
 *   /                      the web page (web/index.html)
 *   /api/status            all settings as json
 *   /api/set?key=value&..  change settings, answers like /api/status
 *   /?key=value            the old single commands, still used by older plugins
 *
 * Everything runs in the main thread. The sockets of the clients are only read when
 * there is something to read, so that a silent client can't block anything.
 */

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "component.h"
#include "log.h"
#include "parse-conf.h"
#include "program.h"
#include "util.h"
#include "webif.h"
#include "webif-page.h"

#define LOGNAME            "webif: "

#define MAX_LISTENERS      2
#define MAX_CLIENTS        8
#define MAX_REQUEST        4096
#define MAX_PARAMS         24
#define CLIENT_TIMEOUT     5	// seconds

enum setting_target
{
	target_sink,
	target_audio,
	target_mood,
	target_white,
	target_fire,
	target_color
};

struct setting
{
	const char *key;
	enum setting_target target;
	int cmd;
	double max;
	int decimals;	// 2: the component works with hundredths of the value
	int set_scale;
	int in_api;
	double min;
};

// the old commands are searched in this order
static const struct setting settings[] =
{
	{ "brightness", target_sink, ambitv_special_sinkcommand_brightness, 100, 0, 1, 1 },
	{ "gamma-red", target_sink, ambitv_special_sinkcommand_gamma_red, 9.99, 2, 100, 1 },
	{ "gamma-green", target_sink, ambitv_special_sinkcommand_gamma_green, 9.99, 2, 100, 1 },
	{ "gamma-blue", target_sink, ambitv_special_sinkcommand_gamma_blue, 9.99, 2, 100, 1 },
	{ "intensity-red", target_sink, ambitv_special_sinkcommand_intensity_red, 100, 0, 100, 1 },
	{ "intensity-green", target_sink, ambitv_special_sinkcommand_intensity_green, 100, 0, 100, 1 },
	{ "intensity-blue", target_sink, ambitv_special_sinkcommand_intensity_blue, 100, 0, 100, 1 },
	{ "intensity-min-red", target_sink, ambitv_special_sinkcommand_min_intensity_red, 100, 0, 100, 1 },
	{ "intensity-min-green", target_sink, ambitv_special_sinkcommand_min_intensity_green, 100, 0, 100, 1 },
	{ "intensity-min-blue", target_sink, ambitv_special_sinkcommand_min_intensity_blue, 100, 0, 100, 1 },
	{ "typey", target_audio, ambitv_special_audiocommand_type, 1000, 0, 1, 0 },
	{ "sensitivity", target_audio, ambitv_special_audiocommand_sensitivity, 1000, 0, 1, 1 },
	{ "smoothing", target_audio, ambitv_special_audiocommand_smoothing, 7, 0, 1, 1 },
	{ "linear", target_audio, ambitv_special_audiocommand_linear, 1, 0, 1, 1 },
	// not "mood-mode", the old commands would take that for "mode"
	{ "mood-type", target_mood, ambitv_special_moodcommand_mode, 2, 0, 1, 1 },
	{ "mood-speed", target_mood, ambitv_special_moodcommand_speed, 100, 2, 100, 1 },
	{ "white-temp", target_white, ambitv_special_whitecommand_temperature, WHITE_LIGHT_MAX_TEMPERATURE, 0, 1, 1, WHITE_LIGHT_MIN_TEMPERATURE },
	{ "fire-intensity", target_fire, ambitv_special_firecommand_intensity, 100, 0, 1, 1 },
	{ "rgb", target_color, 0, 0, 0, 1, 1 },
};

#define NUM_SETTINGS       ((int) (sizeof(settings) / sizeof(settings[0])))

struct client
{
	int fd;
	time_t since;
	int len;
	char buf[MAX_REQUEST + 1];
};

struct strbuf
{
	char *data;
	size_t len, size;
	int failed;
};

struct param
{
	char *key, *value;
};

static struct ambitv_webif_ops ops;
static int listeners[MAX_LISTENERS];
static int num_listeners;
static struct client clients[MAX_CLIENTS];
static int initialized;

/* ---- helpers ---- */

static time_t monotonic_seconds(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return ts.tv_sec;
}

static void sb_append(struct strbuf *sb, const char *data, size_t len)
{
	if (sb->failed)
		return;

	if (sb->len + len + 1 > sb->size)
	{
		size_t size = (sb->len + len + 1) * 2;
		char *tmp = (char *) realloc(sb->data, size);

		if (NULL == tmp)
		{
			sb->failed = 1;
			return;
		}

		sb->data = tmp;
		sb->size = size;
	}

	memcpy(sb->data + sb->len, data, len);
	sb->len += len;
	sb->data[sb->len] = 0;
}

static void sb_printf(struct strbuf *sb, const char *fmt, ...)
{
	char tmp[256];
	va_list ap;
	int len;

	va_start(ap, fmt);
	len = vsnprintf(tmp, sizeof(tmp), fmt, ap);
	va_end(ap);

	if (len < 0 || len >= (int) sizeof(tmp))
		sb->failed = 1;
	else
		sb_append(sb, tmp, len);
}

static int utf8_sequence_length(const unsigned char *s)
{
	int i, len;

	if (s[0] >= 0xc2 && s[0] <= 0xdf)
		len = 2;
	else if (s[0] >= 0xe0 && s[0] <= 0xef)
		len = 3;
	else if (s[0] >= 0xf0 && s[0] <= 0xf4)
		len = 4;
	else
		return 0;

	for (i = 1; i < len; i++)
		if ((s[i] & 0xc0) != 0x80)
			return 0;

	return len;
}

static void sb_json_string(struct strbuf *sb, const char *str)
{
	const unsigned char *s = (const unsigned char *) str;

	sb_append(sb, "\"", 1);

	while (*s)
	{
		int len;

		if ('"' == *s || '\\' == *s)
		{
			sb_printf(sb, "\\%c", *s);
			s++;
		}
		else if (*s >= 0x20 && *s < 0x7f)
			sb_append(sb, (const char *) s++, 1);
		else if ((len = utf8_sequence_length(s)) > 0)
		{
			sb_append(sb, (const char *) s, len);
			s += len;
		}
		else
			// control character, or a config file in latin-1
			sb_printf(sb, "\\u%04x", *s++);
	}

	sb_append(sb, "\"", 1);
}

static int parse_number(const char *str, double *value)
{
	char *eptr = NULL;

	// no hex numbers, "nan" or "inf"
	if (!isdigit((unsigned char) *str) && '.' != *str)
		return -1;

	if (strspn(str, "0123456789.") != strlen(str))
		return -1;

	*value = strtod(str, &eptr);

	return (eptr == str || *eptr) ? -1 : 0;
}

static int parse_rgb(const char *str, int *r, int *g, int *b)
{
	unsigned int ur, ug, ub;

	if (6 != strlen(str) || 6 != strspn(str, "0123456789abcdefABCDEF"))
		return -1;

	sscanf(str, "%2x%2x%2x", &ur, &ug, &ub);
	*r = ur;
	*g = ug;
	*b = ub;

	return 0;
}

/* ---- settings ---- */

static void *find_active_or_any(const char *group)
{
	void *component = ambitv_component_find_in_group(group, 1);

	return component ? component : ambitv_component_find_in_group(group, 0);
}

static void *setting_component(const struct setting *setting)
{
	switch (setting->target)
	{
		case target_sink:
		{
			struct ambitv_sink_component *sink = (struct ambitv_sink_component *) find_active_or_any("led-");

			return (sink && ambitv_component_type_sink == sink->type && sink->f_set_output_to_rgb) ? sink : NULL;
		}

		default:
		{
			const char *group = (target_audio == setting->target) ? "audio-proc" :
				(target_mood == setting->target) ? "mood" :
				(target_white == setting->target) ? "white" :
				(target_fire == setting->target) ? "fire" : "web";
			struct ambitv_processor_component *processor =
				(struct ambitv_processor_component *) find_active_or_any(group);

			return (processor && ambitv_component_type_processor == processor->type && processor->f_consume_frame) ?
				   processor : NULL;
		}
	}
}

static int setting_text(const struct setting *setting, char *text, size_t size)
{
	void *component = setting_component(setting);
	struct ambitv_processor_component *processor = (struct ambitv_processor_component *) component;
	int val;

	if (NULL == component)
		return -1;

	switch (setting->target)
	{
		case target_sink:
			val = ((struct ambitv_sink_component *) component)->f_set_output_to_rgb(
				(struct ambitv_sink_component *) component, setting->cmd, 0, 1, 0);
			break;

		case target_audio:
		case target_mood:
		case target_white:
		case target_fire:
			val = processor->f_consume_frame(processor, NULL, 0, 1, 0, setting->cmd);
			break;

		default:
			val = processor->f_consume_frame(processor, NULL, 0, 0, 0, 0);
			snprintf(text, size, "%06X", val & 0xffffff);
			return 0;
	}

	if (setting->decimals)
		snprintf(text, size, "%d.%02d", val / 100, val % 100);
	else
		snprintf(text, size, "%d", val);

	return 0;
}

static int setting_valid(const struct setting *setting, const char *text)
{
	double val;
	int r = 0, g = 0, b = 0;

	if (target_color == setting->target)
		return 0 == parse_rgb(text, &r, &g, &b);

	return 0 == parse_number(text, &val) && val >= setting->min && val <= setting->max;
}

static int setting_apply(const struct setting *setting, const char *text)
{
	void *component = setting_component(setting);
	struct ambitv_processor_component *processor = (struct ambitv_processor_component *) component;
	double val = 0;
	int r = 0, g = 0, b = 0;

	if (NULL == component || !setting_valid(setting, text))
		return -1;

	if (target_color == setting->target)
	{
		parse_rgb(text, &r, &g, &b);
		return processor->f_consume_frame(processor, NULL, 1, r, g, b);
	}

	parse_number(text, &val);
	if (setting->decimals)
		val = val * setting->set_scale + 0.5;
	else
		val = (int) val * setting->set_scale;

	if (target_sink != setting->target)
		return processor->f_consume_frame(processor, NULL, 0, 0, (int) val, setting->cmd);

	return ((struct ambitv_sink_component *) component)->f_set_output_to_rgb(
		(struct ambitv_sink_component *) component, setting->cmd, (int) val, 0, 0);
}

/* ---- programs ---- */

// the titles are the comments behind the program names in the configuration file
static void append_program_title(struct strbuf *sb, const char *name)
{
	char line[512], title[128] = "", *s, *e;
	size_t len = strlen(name);
	FILE *fh = fopen(ops.config_path, "r");

	if (NULL != fh)
	{
		while (!*title && fgets(line, sizeof(line), fh))
		{
			s = line + strspn(line, " \t");
			if ('&' != *s || strncmp(s + 1, name, len) || !strchr(" \t{\r\n", s[1 + len]))
				continue;

			if (NULL == (s = strchr(s, '#')))
				break;

			s += 1 + strspn(s + 1, " \t");
			for (e = s + strlen(s); e > s && isspace((unsigned char) e[-1]); e--)
				;
			*e = 0;
			snprintf(title, sizeof(title), "%s", s);
		}
		fclose(fh);
	}

	if (!*title)
	{
		snprintf(title, sizeof(title), "%s", strncmp(name, "program_", 8) ? name : name + 8);
		for (s = title; *s; s++)
			if ('_' == *s)
				*s = ' ';
	}

	sb_json_string(sb, title);
}

static const char *program_kind(const struct ambitv_program *program)
{
	int i;

	for (i = 0; i < program->num_components; i++)
	{
		const struct ambitv_processor_component *component =
			(const struct ambitv_processor_component *) program->components[i];

		if (ambitv_component_type_processor == component->type)
		{
			if (strstr(component->name, "audio-proc"))
				return "audio";
			if (strstr(component->name, "mood"))
				return "mood";
			if (strstr(component->name, "white"))
				return "white";
			if (strstr(component->name, "fire"))
				return "fire";
			if (strstr(component->name, "web"))
				return "color";
		}
	}

	return "";
}

/* ---- responses ---- */

static void send_all(int fd, const char *data, size_t len)
{
	while (len > 0)
	{
		ssize_t ret = send(fd, data, len, MSG_NOSIGNAL);

		if (ret < 0 && EINTR == errno)
			continue;

		if (ret <= 0)
			return;

		data += ret;
		len -= ret;
	}
}

static void send_response(int fd, const char *status, const char *type, const char *data, size_t len)
{
	char header[256];

	snprintf(header, sizeof(header),
		"HTTP/1.1 %s\r\n"
		"Content-Type: %s; charset=utf-8\r\n"
		"Content-Length: %lu\r\n"
		"Cache-Control: no-store\r\n"
		"Connection: close\r\n"
		"\r\n", status, type, (unsigned long) len);

	send_all(fd, header, strlen(header));
	send_all(fd, data, len);
}

static void send_error(int fd, const char *status, const char *reason, const char *detail)
{
	struct strbuf sb;

	memset(&sb, 0, sizeof(sb));
	sb_printf(&sb, "{\"error\":\"%s\"", reason);
	if (NULL != detail)
	{
		sb_printf(&sb, ",\"key\":");
		sb_json_string(&sb, detail);
	}
	sb_printf(&sb, "}\n");

	if (!sb.failed)
		send_response(fd, status, "application/json", sb.data, sb.len);
	free(sb.data);
}

static void send_status(int fd)
{
	struct strbuf sb;
	const char *waiting = ambitv_component_waiting_source();
	char text[32];
	int i, first = 1;

	memset(&sb, 0, sizeof(sb));

	sb_printf(&sb, "{\"api\":1,\"on\":%s,\"mode\":%d,\"waiting_for\":",
		ops.f_is_on() ? "true" : "false", ops.f_get_mode());
	if (NULL != waiting)
		sb_json_string(&sb, waiting);
	else
		sb_printf(&sb, "null");

	sb_printf(&sb, ",\"modes\":[");
	for (i = 0; i < ambitv_num_programs; i++)
	{
		sb_printf(&sb, "%s{\"id\":%d,\"name\":", i ? "," : "", i);
		sb_json_string(&sb, ambitv_programs[i]->name);
		sb_printf(&sb, ",\"title\":");
		append_program_title(&sb, ambitv_programs[i]->name);
		sb_printf(&sb, ",\"kind\":\"%s\"}", program_kind(ambitv_programs[i]));
	}

	sb_printf(&sb, "],\"values\":{");
	for (i = 0; i < NUM_SETTINGS; i++)
	{
		const char *quote = (target_color == settings[i].target) ? "\"" : "";

		if (!settings[i].in_api || setting_text(&settings[i], text, sizeof(text)) < 0)
			continue;

		sb_printf(&sb, "%s\"%s\":%s%s%s", first ? "" : ",", settings[i].key, quote, text, quote);
		first = 0;
	}
	sb_printf(&sb, "}}\n");

	if (sb.failed)
		send_error(fd, "500 Internal Server Error", "out of memory", NULL);
	else
		send_response(fd, "200 OK", "application/json", sb.data, sb.len);
	free(sb.data);
}

/* ---- api ---- */

static void url_decode(char *str)
{
	char *out = str;

	while (*str)
	{
		if ('%' == *str && isxdigit((unsigned char) str[1]) && isxdigit((unsigned char) str[2]))
		{
			char hex[3] = { str[1], str[2], 0 };

			*out++ = (char) strtol(hex, NULL, 16);
			str += 3;
		}
		else if ('+' == *str)
		{
			*out++ = ' ';
			str++;
		}
		else
			*out++ = *str++;
	}
	*out = 0;
}

static const struct setting *find_api_setting(const char *key)
{
	int i;

	for (i = 0; i < NUM_SETTINGS; i++)
		if (settings[i].in_api && 0 == strcmp(settings[i].key, key))
			return &settings[i];

	return NULL;
}

// "off", "on" (the last program again) or the index of a program
static int parse_mode(const char *text, int *mode)
{
	double val;

	if (0 == strcmp(text, "off"))
		*mode = -1;
	else if (0 == strcmp(text, "on"))
		*mode = ops.f_get_mode();
	else if (0 == parse_number(text, &val) && val < ambitv_num_programs && !strchr(text, '.'))
		*mode = (int) val;
	else
		return -1;

	return 0;
}

static void handle_api_set(int fd, char *query)
{
	struct param params[MAX_PARAMS];
	int i, num = 0, mode = -1;
	char *part, *save = NULL;

	// check everything first, so that a request is either applied completely or not at all
	for (part = query ? strtok_r(query, "&", &save) : NULL; part; part = strtok_r(NULL, "&", &save))
	{
		const struct setting *setting;
		struct param *param = &params[num];
		char *eq = strchr(part, '=');

		if (num++ >= MAX_PARAMS)
		{
			send_error(fd, "400 Bad Request", "too many parameters", NULL);
			return;
		}

		if (NULL != eq)
			*eq++ = 0;
		param->key = part;
		param->value = eq ? eq : part + strlen(part);
		url_decode(param->key);
		url_decode(param->value);

		if (0 == strcmp(param->key, "mode"))
		{
			if (parse_mode(param->value, &mode) < 0)
			{
				send_error(fd, "400 Bad Request", "invalid value", param->key);
				return;
			}
			continue;
		}

		if (NULL == (setting = find_api_setting(param->key)))
		{
			send_error(fd, "400 Bad Request", "unknown key", param->key);
			return;
		}

		if (!setting_valid(setting, param->value))
		{
			send_error(fd, "400 Bad Request", "invalid value", param->key);
			return;
		}

		if (NULL == setting_component(setting))
		{
			send_error(fd, "409 Conflict", "not available with this configuration", param->key);
			return;
		}
	}

	if (0 == num)
	{
		send_error(fd, "400 Bad Request", "no parameters", NULL);
		return;
	}

	for (i = 0; i < num; i++)
	{
		int ret;

		if (0 == strcmp(params[i].key, "mode"))
		{
			parse_mode(params[i].value, &mode);
			ret = ops.f_set_mode(mode);
		}
		else
			ret = setting_apply(find_api_setting(params[i].key), params[i].value);

		if (ret < 0)
		{
			send_error(fd, "500 Internal Server Error", "failed to apply", params[i].key);
			return;
		}
	}

	send_status(fd);
}

/* ---- old commands ---- */

static void send_config_file(int fd, bool bb)
{
	char buf[1024];
	size_t len;
	long size;
	FILE *fh = fopen(ops.config_path, "r");

	if (NULL == fh)
	{
		netif_send(fd, "ERR\n", 0, NETIF_MODE_SINGLE, bb);
		return;
	}

	fseek(fh, 0L, SEEK_END);
	size = ftell(fh);
	fseek(fh, 0L, SEEK_SET);

	if (size > 0)
		netif_send(fd, NULL, size, NETIF_MODE_FIRST, bb);
	while ((len = fread(buf, 1, sizeof(buf), fh)) > 0)
		send_all(fd, buf, len);
	fclose(fh);
}

static void handle_old_command(int fd, const char *query, bool bb)
{
	char value[32] = "", reply[40], needle[32];
	const char *start;
	int i, ret = -1, answered = 0;

	if (strstr(query, "getconfig"))
	{
		send_config_file(fd, bb);
		return;
	}

	if (NULL != (start = strchr(query, '=')))
		sscanf(start + 1, "%31[^ \t\r\n&]", value);

	if (NULL != start && strstr(query, "mode="))
	{
		if (*value)
		{
			double val;

			// everything that is not a valid program switches off
			if (parse_number(value, &val) < 0 || val >= ambitv_num_programs)
				val = -1;
			ret = ops.f_set_mode((int) val);
		}
		else
		{
			snprintf(reply, sizeof(reply), "%d\r\n", ops.f_get_mode());
			answered = 1;
		}
	}
	else if (NULL != start)
	{
		for (i = 0; i < NUM_SETTINGS; i++)
		{
			snprintf(needle, sizeof(needle), "%s=", settings[i].key);
			if (!strstr(query, needle))
				continue;

			if (*value)
				ret = setting_apply(&settings[i], value);
			else if (0 == setting_text(&settings[i], value, sizeof(value)))
			{
				snprintf(reply, sizeof(reply), "%s\r\n", value);
				answered = 1;
			}
			break;
		}
	}

	if (!answered)
		snprintf(reply, sizeof(reply), "%s", (ret < 0) ? "ERR\n" : "OK \n");

	netif_send(fd, reply, 0, NETIF_MODE_SINGLE, bb);
}

/* ---- connections ---- */

static int is_http(const char *request)
{
	return 0 == strncmp(request, "GET ", 4) || 0 == strncmp(request, "POST ", 5) || 0 == strncmp(request, "HEAD ", 5);
}

static void handle_request(struct client *client)
{
	char *target = client->buf, *end, *query;
	bool bb = strstr(client->buf, "Connection: close") ? true : false;

	if (!is_http(client->buf))
	{
		// plain text commands, f.e. with netcat
		target[strcspn(target, "\r\n")] = 0;
		handle_old_command(client->fd, target, bb);
		return;
	}

	target = strchr(target, ' ') + 1;
	end = target + strcspn(target, " \r\n");
	*end = 0;

	if (NULL != (query = strchr(target, '?')))
		*query++ = 0;

	if (0 == strcmp(target, "/api/status"))
		send_status(client->fd);
	else if (0 == strcmp(target, "/api/set"))
		handle_api_set(client->fd, query);
	else if (0 == strncmp(target, "/api/", 5))
		send_error(client->fd, "404 Not Found", "not found", NULL);
	else if (query && *query)
		handle_old_command(client->fd, query, bb);
	else if (0 == strcmp(target, "/") || 0 == strcmp(target, "/index.html"))
		send_response(client->fd, "200 OK", "text/html", webif_page, sizeof(webif_page) - 1);
	else
		send_response(client->fd, "404 Not Found", "text/plain", "not found\n", 10);
}

static int request_complete(const struct client *client)
{
	if (is_http(client->buf))
		return strstr(client->buf, "\r\n\r\n") || strstr(client->buf, "\n\n");

	return client->len >= 5 && strchr(client->buf, '\n');
}

static void close_client(struct client *client)
{
	char rest[256];

	// unread data would reset the connection before the answer has arrived
	shutdown(client->fd, SHUT_WR);
	while (recv(client->fd, rest, sizeof(rest), MSG_DONTWAIT) > 0)
		;

	close(client->fd);
	client->fd = -1;
}

static void read_client(struct client *client)
{
	ssize_t ret = recv(client->fd, client->buf + client->len, MAX_REQUEST - client->len, MSG_DONTWAIT);

	if (ret < 0)
	{
		if (EINTR != errno && EAGAIN != errno && EWOULDBLOCK != errno)
			close_client(client);
		return;
	}

	client->len += ret;
	client->buf[client->len] = 0;

	if (request_complete(client) || (0 == ret && client->len > 0 && !is_http(client->buf)))
	{
		handle_request(client);
		close_client(client);
	}
	else if (0 == ret)
		close_client(client);
	else if (client->len >= MAX_REQUEST)
	{
		send_error(client->fd, "431 Request Header Fields Too Large", "request too large", NULL);
		close_client(client);
	}
}

static void accept_client(int listener)
{
	struct client *client = NULL;
	struct timeval tv = { 2, 0 };
	int i, fd = accept(listener, NULL, NULL);

	if (fd < 0)
		return;

	if (fd >= FD_SETSIZE)
	{
		close(fd);
		return;
	}

	// take a free place, or the one of the client that is waiting for the longest time
	for (i = 0; i < MAX_CLIENTS; i++)
	{
		if (clients[i].fd < 0)
		{
			client = &clients[i];
			break;
		}
		if (NULL == client || clients[i].since < client->since)
			client = &clients[i];
	}

	if (client->fd >= 0)
		close_client(client);

	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

	client->fd = fd;
	client->since = monotonic_seconds();
	client->len = 0;
	client->buf[0] = 0;
}

int ambitv_webif_open(int port, const struct ambitv_webif_ops *webif_ops)
{
	struct sockaddr_in addr;
	int i, fd, one = 1;

	if (!initialized)
	{
		for (i = 0; i < MAX_CLIENTS; i++)
			clients[i].fd = -1;
		initialized = 1;
	}

	ops = *webif_ops;

	if (num_listeners >= MAX_LISTENERS)
		return -1;

	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
	{
		ambitv_log(ambitv_log_error, LOGNAME "failed to open a socket: %d (%s).\n", errno, strerror(errno));
		return -1;
	}

	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	// otherwise the port stays blocked for a minute after a restart
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_ANY);
	addr.sin_port = htons(port);

	if (bind(fd, (struct sockaddr *) &addr, sizeof(addr)) < 0 || listen(fd, 5) < 0)
	{
		ambitv_log(ambitv_log_error, LOGNAME "failed to listen on port %d: %d (%s).\n", port, errno, strerror(errno));
		close(fd);
		return -1;
	}

	listeners[num_listeners++] = fd;
	ambitv_log(ambitv_log_info, LOGNAME "listening on port %d.\n", port);

	return 0;
}

int ambitv_webif_prepare_fds(fd_set *fds, int maxfd)
{
	int i;

	for (i = 0; i < num_listeners; i++)
	{
		FD_SET(listeners[i], fds);
		if (listeners[i] > maxfd)
			maxfd = listeners[i];
	}

	for (i = 0; initialized && i < MAX_CLIENTS; i++)
	{
		if (clients[i].fd < 0)
			continue;

		FD_SET(clients[i].fd, fds);
		if (clients[i].fd > maxfd)
			maxfd = clients[i].fd;
	}

	return maxfd;
}

void ambitv_webif_handle_fds(fd_set *fds)
{
	int i;
	time_t now = monotonic_seconds();

	for (i = 0; initialized && i < MAX_CLIENTS; i++)
	{
		if (clients[i].fd < 0)
			continue;

		if (FD_ISSET(clients[i].fd, fds))
			read_client(&clients[i]);
		else if (now - clients[i].since > CLIENT_TIMEOUT)
			close_client(&clients[i]);
	}

	// afterwards, because new clients may reuse the numbers in the set
	for (i = 0; i < num_listeners; i++)
		if (FD_ISSET(listeners[i], fds))
			accept_client(listeners[i]);
}

void ambitv_webif_close(void)
{
	int i;

	for (i = 0; initialized && i < MAX_CLIENTS; i++)
		if (clients[i].fd >= 0)
			close_client(&clients[i]);

	while (num_listeners > 0)
		close(listeners[--num_listeners]);
}
