// SPDX-License-Identifier: GPL-3.0-or-later
/* port.h - what the C libraries of Windows and of the other systems (PS Vita, Linux for tests) name differently. */
#ifndef PORT_H
#define PORT_H
#ifndef _WIN32
#include <stdio.h>
#include <strings.h>
#define _stricmp strcasecmp
#define _fseeki64(f, at, from) fseek(f, (long)(at), from)   /* no image of these games is near 2 GB */
#endif
#endif
