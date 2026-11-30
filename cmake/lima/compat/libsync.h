/*
 * PROJECT:     LiberNT Mali-450 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     libsync entry points the lima driver references, routed to the D3DKMT winsys
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef LIMA_COMPAT_LIBSYNC_H
#define LIMA_COMPAT_LIBSYNC_H

#include "winsys/lima/d3dkmt/lima_d3dkmt_public.h"

static inline int
sync_wait(int fd, int timeout)
{
   return lima_d3dkmt_sync_wait(fd, timeout);
}

static inline int
sync_accumulate(const char *name, int *fd1, int fd2)
{
   return lima_d3dkmt_sync_accumulate(name, fd1, fd2);
}

#endif
