/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     pthread mutex subset Panfrost uses, mapped to C11 mutexes
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef PANFROST_COMPAT_PTHREAD_H
#define PANFROST_COMPAT_PTHREAD_H

#include "c11/threads.h"

typedef mtx_t pthread_mutex_t;

static inline int
pthread_mutex_init(pthread_mutex_t *mutex, const void *attr)
{
   (void)attr;
   return mtx_init(mutex, mtx_plain) == thrd_success ? 0 : -1;
}

static inline int
pthread_mutex_lock(pthread_mutex_t *mutex)
{
   return mtx_lock(mutex) == thrd_success ? 0 : -1;
}

static inline int
pthread_mutex_unlock(pthread_mutex_t *mutex)
{
   return mtx_unlock(mutex) == thrd_success ? 0 : -1;
}

static inline int
pthread_mutex_destroy(pthread_mutex_t *mutex)
{
   mtx_destroy(mutex);
   return 0;
}

#endif
