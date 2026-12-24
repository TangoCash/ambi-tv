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

#ifndef __AMBITV_WEBIF_H__
#define __AMBITV_WEBIF_H__

#include <sys/select.h>

struct ambitv_webif_ops
{
	const char *config_path;

	// index of the selected program, also while switched off
	int (*f_get_mode)(void);
	int (*f_is_on)(void);
	// run the program with this index, or switch off if it is negative
	int (*f_set_mode)(int);
};

int ambitv_webif_open(int port, const struct ambitv_webif_ops *ops);

// adds all sockets to the set and returns the highest one (or maxfd)
int ambitv_webif_prepare_fds(fd_set *fds, int maxfd);

void ambitv_webif_handle_fds(fd_set *fds);

void ambitv_webif_close(void);

#endif // __AMBITV_WEBIF_H__
