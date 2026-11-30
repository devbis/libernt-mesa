/*
 * PROJECT:     LiberNT Mali-450 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     libdrm entry points the lima driver references, routed to the D3DKMT winsys
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef LIMA_COMPAT_XF86DRM_H
#define LIMA_COMPAT_XF86DRM_H

#include <errno.h>
#include <stddef.h>
#include <stdint.h>

#include "drm-uapi/drm.h"
#include "winsys/lima/d3dkmt/lima_d3dkmt_public.h"

#define DRM_SYNCOBJ_CREATE_SIGNALED 0x1u
#define DRM_CLOEXEC 0x80000
#define DRM_RDWR 0x2
#define DRM_BUS_PLATFORM 2

typedef struct _drmVersion {
   int version_major;
   int version_minor;
   int version_patchlevel;
   int name_len;
   char *name;
} drmVersion, *drmVersionPtr;

typedef struct _drmPlatformDeviceInfo {
   char **compatible;
} drmPlatformDeviceInfo, *drmPlatformDeviceInfoPtr;

typedef struct _drmDevice {
   int bustype;
   union {
      drmPlatformDeviceInfoPtr platform;
   } deviceinfo;
} drmDevice, *drmDevicePtr;

/* Version 1.0 keeps lima off the growable heap BO, which the miniport cannot back. */
static inline drmVersionPtr
drmGetVersion(int fd)
{
   static char name[] = "lima";
   static drmVersion version = {1, 0, 0, 4, name};

   (void)fd;
   return &version;
}

static inline void
drmFreeVersion(drmVersionPtr version)
{
   (void)version;
}

static inline int
drmGetDevice2(int fd, uint32_t flags, drmDevicePtr *device)
{
   (void)fd;
   (void)flags;
   (void)device;
   return -ENOSYS;
}

static inline void
drmFreeDevice(drmDevicePtr *device)
{
   (void)device;
}

static inline int
drmIoctl(int fd, unsigned long request, void *arg)
{
   return lima_d3dkmt_ioctl(fd, request, arg);
}

static inline int
drmSyncobjCreate(int fd, uint32_t flags, uint32_t *handle)
{
   return lima_d3dkmt_syncobj_create(fd, flags, handle);
}

static inline int
drmSyncobjDestroy(int fd, uint32_t handle)
{
   return lima_d3dkmt_syncobj_destroy(fd, handle);
}

static inline int
drmSyncobjWait(int fd, uint32_t *handles, unsigned count, int64_t timeout, unsigned flags, uint32_t *first)
{
   return lima_d3dkmt_syncobj_wait(fd, handles, count, timeout, flags, first);
}

static inline int
drmSyncobjImportSyncFile(int fd, uint32_t handle, int sync_fd)
{
   return lima_d3dkmt_syncobj_import_sync_file(fd, handle, sync_fd);
}

static inline int
drmSyncobjExportSyncFile(int fd, uint32_t handle, int *sync_fd)
{
   return lima_d3dkmt_syncobj_export_sync_file(fd, handle, sync_fd);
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
