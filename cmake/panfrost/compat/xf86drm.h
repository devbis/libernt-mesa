/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     libdrm entry points Panfrost references; every one fails on Windows
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef PANFROST_COMPAT_XF86DRM_H
#define PANFROST_COMPAT_XF86DRM_H

#include <errno.h>
#include <stddef.h>
#include <stdint.h>

#define DRM_SYNCOBJ_CREATE_SIGNALED          (1 << 0)
#define DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL      (1 << 0)

typedef struct _drmVersion {
   int version_major;
   int version_minor;
   int version_patchlevel;
   int name_len;
   char *name;
} drmVersion, *drmVersionPtr;

static inline drmVersionPtr
drmGetVersion(int fd)
{
   (void)fd;
   return NULL;
}

static inline void
drmFreeVersion(drmVersionPtr version)
{
   (void)version;
}

static inline int
drmCloseBufferHandle(int fd, uint32_t handle)
{
   (void)fd;
   (void)handle;
   return -ENOSYS;
}

static inline int
drmIoctl(int fd, unsigned long request, void *arg)
{
   (void)fd;
   (void)request;
   (void)arg;
   errno = ENOSYS;
   return -1;
}

static inline int
drmSyncobjCreate(int fd, uint32_t flags, uint32_t *handle)
{
   (void)fd;
   (void)flags;
   *handle = 0;
   return 0;
}

static inline int
drmSyncobjDestroy(int fd, uint32_t handle)
{
   (void)fd;
   (void)handle;
   return 0;
}

static inline int
drmSyncobjWait(int fd, uint32_t *handles, unsigned count, int64_t timeout, unsigned flags, uint32_t *first)
{
   (void)fd;
   (void)handles;
   (void)count;
   (void)timeout;
   (void)flags;
   (void)first;
   return 0;
}

static inline int
drmSyncobjImportSyncFile(int fd, uint32_t handle, int sync_fd)
{
   (void)fd;
   (void)handle;
   (void)sync_fd;
   return -ENOSYS;
}

static inline int
drmSyncobjExportSyncFile(int fd, uint32_t handle, int *sync_fd)
{
   (void)fd;
   (void)handle;
   *sync_fd = -1;
   return -ENOSYS;
}

static inline int
drmSyncobjFDToHandle(int fd, int syncobj_fd, uint32_t *handle)
{
   (void)fd;
   (void)syncobj_fd;
   (void)handle;
   return -ENOSYS;
}

static inline int
drmPrimeFDToHandle(int fd, int prime_fd, uint32_t *handle)
{
   (void)fd;
   (void)prime_fd;
   (void)handle;
   return -ENOSYS;
}

static inline int
drmPrimeHandleToFD(int fd, uint32_t handle, uint32_t flags, int *prime_fd)
{
   (void)fd;
   (void)handle;
   (void)flags;
   (void)prime_fd;
   return -ENOSYS;
}

#endif
