/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Force-included declarations Panfrost expects from a POSIX libc
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef PANFROST_WIN32_COMPAT_H
#define PANFROST_WIN32_COMPAT_H

#include <malloc.h>
#include <string.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <pthread.h>
#include "util/os_time.h"

#define CLOCK_MONOTONIC 1
#define random          rand

static inline int
clock_gettime(int clock_id, struct timespec *ts)
{
   int64_t ns = os_time_get_nano();

   (void)clock_id;
   ts->tv_sec = ns / 1000000000;
   ts->tv_nsec = ns % 1000000000;
   return 0;
}

static inline int
asprintf(char **out, const char *fmt, ...)
{
   va_list args;
   int len;

   va_start(args, fmt);
   len = vsnprintf(NULL, 0, fmt, args);
   va_end(args);
   if (len < 0 || !(*out = (char *)malloc((size_t)len + 1)))
      return -1;
   va_start(args, fmt);
   vsnprintf(*out, (size_t)len + 1, fmt, args);
   va_end(args);
   return len;
}

#define strncasecmp _strnicmp
#define strcasecmp  _stricmp

#endif
