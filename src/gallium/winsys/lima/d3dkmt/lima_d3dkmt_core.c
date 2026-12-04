/*
 * PROJECT:     LiberNT Mali-450 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Emulates the lima DRM ioctls Mesa issues on top of m450kmt (D3DKMT)
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <stdio.h>
#include <windows.h>
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "util/os_time.h"
#include "util/u_thread.h"
#include "drm-uapi/drm.h"
#include "drm-uapi/lima_drm.h"
#include "m450kmt.h"
#include "lima_d3dkmt_public.h"
#include "lima_d3dkmt_va.h"

#define LIMA_D3DKMT_MAX_DEVICES 16
#define LIMA_D3DKMT_FD_BASE 0x40100000
#define LIMA_D3DKMT_MAX_SYNC_FILES 1024
#define LIMA_D3DKMT_SYNC_FD_BASE 0x41000000
#define LIMA_D3DKMT_FENCE_SLOTS 16
#define LIMA_D3DKMT_MAX_CTX 64
#define LIMA_D3DKMT_MAX_SYNCOBJ 256
#define LIMA_D3DKMT_VA_BASE 0x00010000u
#define LIMA_D3DKMT_VA_LIMIT 0xFFF00000u
#define LIMA_D3DKMT_MAX_PP M450PACK_MAX_PP
#define LIMA_D3DKMT_SYNCOBJ_SIGNALED (1u << 0)
#define LIMA_D3DKMT_SYNCOBJ_WAIT_ALL (1u << 0)

struct lima_d3dkmt_bo {
   bool used;
   M450KMT_BO kmt;
   uint32_t va;
   uint32_t size;
   uint32_t flags;
   bool mapped;
   /* Created before the first context: screen-lifetime data (lima's pp_buffer) that GP and PP jobs read through
    * their page tables without listing it. Linux keeps every BO of a context mapped; here it is added to each job. */
   bool persistent;
   uint64_t last_access;
   uint64_t last_write;
};

struct lima_d3dkmt_syncobj {
   bool used;
   uint64_t seq;
};

/* One-shot window tying the next GEM_CREATE or GEM_OPEN to a D3D runtime resource. */
struct lima_d3dkmt_pending {
   bool active;
   bool open;
   bool consumed;
   bool has_surface;
   void *runtime_resource;
   M450KMT_SURFACE surface;
   uint32_t allocation;
   uint32_t size;
   uint32_t data_size;
   uint8_t data[M450KMT_RESOURCE_DATA_MAX];
};

struct lima_d3dkmt_device {
   M450KMT_DEVICE *kmt;
   bool runtime;
   struct lima_d3dkmt_pending pending;
   M450KMT_INFO info;
   mtx_t lock;
   struct lima_d3dkmt_bo *bos;
   uint32_t bo_count;
   struct lima_va_heap va;
   M450KMT_BO fences[LIMA_D3DKMT_FENCE_SLOTS];
   uint64_t seq;
   uint64_t retired;
   bool ctx_used[LIMA_D3DKMT_MAX_CTX];
   bool ctx_seen;
   struct lima_d3dkmt_syncobj syncobjs[LIMA_D3DKMT_MAX_SYNCOBJ];
};

struct lima_d3dkmt_sync_file {
   bool used;
   int device;
   uint64_t seq;
};

static once_flag registry_once = ONCE_FLAG_INIT;
static mtx_t registry_lock;
static struct lima_d3dkmt_device *registry[LIMA_D3DKMT_MAX_DEVICES];
static struct lima_d3dkmt_sync_file sync_files[LIMA_D3DKMT_MAX_SYNC_FILES];

static void
registry_init(void)
{
   mtx_init(&registry_lock, mtx_plain);
}

static struct lima_d3dkmt_device *
device_lookup(int fd)
{
   struct lima_d3dkmt_device *device = NULL;

   call_once(&registry_once, registry_init);
   if (fd < LIMA_D3DKMT_FD_BASE || fd >= LIMA_D3DKMT_FD_BASE + LIMA_D3DKMT_MAX_DEVICES)
      return NULL;

   mtx_lock(&registry_lock);
   device = registry[fd - LIMA_D3DKMT_FD_BASE];
   mtx_unlock(&registry_lock);
   return device;
}

static struct lima_d3dkmt_bo *
bo_lookup(struct lima_d3dkmt_device *device, uint32_t handle)
{
   if (!handle || handle > device->bo_count || !device->bos[handle - 1].used)
      return NULL;
   return &device->bos[handle - 1];
}

static uint32_t
bo_alloc_handle(struct lima_d3dkmt_device *device)
{
   struct lima_d3dkmt_bo *grown;
   uint32_t count, first_new;

   for (uint32_t i = 0; i < device->bo_count; i++)
      if (!device->bos[i].used)
         return i + 1;

   count = device->bo_count ? device->bo_count * 2 : 64;
   grown = realloc(device->bos, count * sizeof(*grown));
   if (!grown)
      return 0;
   memset(grown + device->bo_count, 0, (count - device->bo_count) * sizeof(*grown));
   first_new = device->bo_count + 1;
   device->bos = grown;
   device->bo_count = count;
   return first_new;
}

static void
bo_release_locked(struct lima_d3dkmt_device *device, struct lima_d3dkmt_bo *bo)
{
   if (bo->mapped)
      m450kmt_bo_unmap(device->kmt, &bo->kmt);
   m450kmt_bo_destroy(device->kmt, &bo->kmt);
   lima_va_free(&device->va, bo->va, bo->size);
   memset(bo, 0, sizeof(*bo));
}

static int
device_register(struct lima_d3dkmt_device *device)
{
   int fd = -1;

   m450kmt_info(device->kmt, &device->info);
   if (!device->info.PpCount)
      goto fail_close;

   mtx_init(&device->lock, mtx_plain);
   lima_va_init(&device->va, LIMA_D3DKMT_VA_BASE, LIMA_D3DKMT_VA_LIMIT);

   for (unsigned i = 0; i < LIMA_D3DKMT_FENCE_SLOTS; i++) {
      if (!M450KMT_OK(m450kmt_bo_create(device->kmt, M450PACK_PAGE_SIZE, &device->fences[i]))) {
         while (i--)
            m450kmt_bo_destroy(device->kmt, &device->fences[i]);
         goto fail_lock;
      }
   }

   mtx_lock(&registry_lock);
   for (unsigned i = 0; i < LIMA_D3DKMT_MAX_DEVICES; i++) {
      if (!registry[i]) {
         registry[i] = device;
         fd = LIMA_D3DKMT_FD_BASE + i;
         break;
      }
   }
   mtx_unlock(&registry_lock);
   if (fd >= 0)
      return fd;

   for (unsigned i = 0; i < LIMA_D3DKMT_FENCE_SLOTS; i++)
      m450kmt_bo_destroy(device->kmt, &device->fences[i]);
fail_lock:
   mtx_destroy(&device->lock);
fail_close:
   m450kmt_close(device->kmt);
   free(device);
   return -1;
}

int
lima_d3dkmt_open(void)
{
   struct lima_d3dkmt_device *device;

   call_once(&registry_once, registry_init);
   device = calloc(1, sizeof(*device));
   if (!device)
      return -1;
   if (!M450KMT_OK(m450kmt_open(&device->kmt))) {
      free(device);
      return -1;
   }
   return device_register(device);
}

int
lima_d3dkmt_open_umd(void *adapter, void *rt_device, const void *callbacks)
{
   struct lima_d3dkmt_device *device;

   call_once(&registry_once, registry_init);
   device = calloc(1, sizeof(*device));
   if (!device)
      return -1;
   if (!M450KMT_OK(m450kmt_open_umd(adapter, rt_device, callbacks, &device->kmt))) {
      free(device);
      return -1;
   }
   device->runtime = true;
   return device_register(device);
}

bool
lima_d3dkmt_runtime_begin(int fd, void *runtime_resource, const struct lima_d3dkmt_surface *surface)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   bool ok = false;

   if (!device || !device->runtime || !runtime_resource)
      return false;
   mtx_lock(&device->lock);
   if (!device->pending.active) {
      memset(&device->pending, 0, sizeof(device->pending));
      device->pending.active = true;
      device->pending.runtime_resource = runtime_resource;
      if (surface) {
         device->pending.has_surface = true;
         device->pending.surface.Width = surface->width;
         device->pending.surface.Height = surface->height;
         device->pending.surface.Pitch = surface->pitch;
         device->pending.surface.BitsPerPixel = surface->bits_per_pixel;
         device->pending.surface.D3dFormat = surface->d3d_format;
         device->pending.surface.Primary = surface->primary;
         device->pending.surface.VidPnSourceId = surface->vidpn_source_id;
      }
      ok = true;
   }
   mtx_unlock(&device->lock);
   return ok;
}

bool
lima_d3dkmt_runtime_set_data(int fd, const void *data, uint32_t size)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   struct lima_d3dkmt_pending *p;
   bool ok = false;

   if (!device || !data || !size || size > M450KMT_RESOURCE_DATA_MAX)
      return false;
   mtx_lock(&device->lock);
   p = &device->pending;
   if (p->active && !p->open && !p->consumed) {
      memcpy(p->data, data, size);
      p->data_size = size;
      ok = true;
   }
   mtx_unlock(&device->lock);
   return ok;
}

bool
lima_d3dkmt_runtime_open_begin(int fd, void *runtime_resource, uint32_t allocation, uint32_t size)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   bool ok = false;

   if (!device || !device->runtime || !runtime_resource || !allocation || !size)
      return false;
   mtx_lock(&device->lock);
   if (!device->pending.active) {
      memset(&device->pending, 0, sizeof(device->pending));
      device->pending.active = true;
      device->pending.open = true;
      device->pending.runtime_resource = runtime_resource;
      device->pending.allocation = allocation;
      device->pending.size = size;
      ok = true;
   }
   mtx_unlock(&device->lock);
   return ok;
}

bool
lima_d3dkmt_runtime_end(int fd)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   bool consumed;

   if (!device)
      return false;
   mtx_lock(&device->lock);
   consumed = device->pending.active && device->pending.consumed;
   memset(&device->pending, 0, sizeof(device->pending));
   mtx_unlock(&device->lock);
   return consumed;
}

/* Scanout flip: the display shows the BO from the next frame on (Restore: back to the desktop). */
int
lima_d3dkmt_flip(int fd, uint32_t handle, uint32_t pitch, uint32_t width, uint32_t height, bool restore)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   struct lima_d3dkmt_bo *bo;
   M450KMT_STATUS status = (M450KMT_STATUS)0xC000000DL;

   if (!device)
      return -1;
   mtx_lock(&device->lock);
   bo = bo_lookup(device, handle);
   if (bo)
      status = restore ? m450kmt_flip_restore(device->kmt, &bo->kmt)
                       : m450kmt_flip(device->kmt, &bo->kmt, pitch, width, height);
   mtx_unlock(&device->lock);
   return M450KMT_OK(status) ? 0 : -1;
}

/* Display overlay (second layer): the BO is shown at x, y over the desktop. off: switches the layer off. */
int
lima_d3dkmt_overlay(int fd, uint32_t handle, uint32_t pitch, uint32_t width, uint32_t height, uint32_t x, uint32_t y,
                    bool off)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   struct lima_d3dkmt_bo *bo;
   M450KMT_STATUS status = (M450KMT_STATUS)0xC000000DL;

   if (!device)
      return -1;
   mtx_lock(&device->lock);
   bo = bo_lookup(device, handle);
   if (bo)
      status = off ? m450kmt_overlay_off(device->kmt, &bo->kmt)
                   : m450kmt_overlay(device->kmt, &bo->kmt, pitch, width, height, x, y);
   mtx_unlock(&device->lock);
   return M450KMT_OK(status) ? 0 : -1;
}

uint32_t
lima_d3dkmt_bo_allocation(int fd, uint32_t handle)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   struct lima_d3dkmt_bo *bo;
   uint32_t allocation = 0;

   if (!device)
      return 0;
   mtx_lock(&device->lock);
   bo = bo_lookup(device, handle);
   if (bo)
      allocation = bo->kmt.hAllocation;
   mtx_unlock(&device->lock);
   return allocation;
}

bool
lima_d3dkmt_rebind(int fd, const uint32_t *handles, void *const *runtime_resources, unsigned count)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   bool ok = true;

   if (!device || !device->runtime || !handles || !runtime_resources)
      return false;
   mtx_lock(&device->lock);
   for (unsigned i = 0; i < count && ok; i++)
      ok = bo_lookup(device, handles[i]) && runtime_resources[i];
   for (unsigned i = 0; i < count && ok; i++)
      m450kmt_bo_set_runtime_resource(&bo_lookup(device, handles[i])->kmt, runtime_resources[i]);
   mtx_unlock(&device->lock);
   return ok;
}

void *
lima_d3dkmt_runtime_context(int fd)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);

   return device && device->runtime ? m450kmt_context(device->kmt) : NULL;
}

void
lima_d3dkmt_close(int fd)
{
   struct lima_d3dkmt_device *device;

   call_once(&registry_once, registry_init);
   if (fd < LIMA_D3DKMT_FD_BASE || fd >= LIMA_D3DKMT_FD_BASE + LIMA_D3DKMT_MAX_DEVICES)
      return;

   mtx_lock(&registry_lock);
   device = registry[fd - LIMA_D3DKMT_FD_BASE];
   registry[fd - LIMA_D3DKMT_FD_BASE] = NULL;
   /* Sync files of a closed device read as signaled. */
   for (unsigned i = 0; i < LIMA_D3DKMT_MAX_SYNC_FILES; i++)
      if (sync_files[i].used && sync_files[i].device == fd - LIMA_D3DKMT_FD_BASE)
         sync_files[i].seq = 0;
   mtx_unlock(&registry_lock);
   if (!device)
      return;

   m450kmt_wait_idle(device->kmt);
   for (uint32_t i = 0; i < device->bo_count; i++)
      if (device->bos[i].used)
         bo_release_locked(device, &device->bos[i]);
   for (unsigned i = 0; i < LIMA_D3DKMT_FENCE_SLOTS; i++)
      m450kmt_bo_destroy(device->kmt, &device->fences[i]);
   m450kmt_close(device->kmt);
   mtx_destroy(&device->lock);
   free(device->bos);
   free(device);
}

/* Jobs retire in submission order, so a later sequence on the same fence slot also covers this one. */
static int
device_wait_seq(struct lima_d3dkmt_device *device, uint64_t seq, int64_t abs_timeout_ns)
{
   M450KMT_BO fence;

   if (!seq)
      return 0;

   mtx_lock(&device->lock);
   if (seq <= device->retired) {
      mtx_unlock(&device->lock);
      return 0;
   }
   fence = device->fences[seq % LIMA_D3DKMT_FENCE_SLOTS];
   mtx_unlock(&device->lock);

   for (;;) {
      M450KMT_STATUS status;
      bool infinite = abs_timeout_ns == INT64_MAX;

      status = m450kmt_bo_wait(device->kmt, &fence, infinite);
      if (M450KMT_OK(status))
         break;
      if (status != M450KMT_STATUS_BUSY)
         return -EIO;
      if (abs_timeout_ns == 0 || os_time_get_nano() >= abs_timeout_ns)
         return -ETIME;
      os_time_sleep(200);
   }

   mtx_lock(&device->lock);
   if (device->retired < seq)
      device->retired = seq;
   mtx_unlock(&device->lock);
   return 0;
}

void *
lima_d3dkmt_bo_map(int fd, uint32_t handle)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   struct lima_d3dkmt_bo *bo;
   void *cpu = NULL;

   if (!device)
      return NULL;

   mtx_lock(&device->lock);
   bo = bo_lookup(device, handle);
   if (bo) {
      if (!bo->mapped) {
         M450KMT_STATUS map_status = m450kmt_bo_map(device->kmt, &bo->kmt, &cpu);

         if (M450KMT_OK(map_status))
            bo->mapped = true;
         else
            fprintf(stderr, "lima d3dkmt: map of handle %u (%u bytes) failed 0x%08x\n", handle, bo->size,
                    (unsigned)map_status);
      }
      if (bo->mapped)
         cpu = bo->kmt.CpuVa;
   }
   mtx_unlock(&device->lock);
   return cpu;
}

void
lima_d3dkmt_bo_unmap(int fd, uint32_t handle)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   struct lima_d3dkmt_bo *bo;

   if (!device)
      return;

   mtx_lock(&device->lock);
   bo = bo_lookup(device, handle);
   if (bo && bo->mapped) {
      m450kmt_bo_unmap(device->kmt, &bo->kmt);
      bo->mapped = false;
   }
   mtx_unlock(&device->lock);
}

static int
ioctl_get_param(struct lima_d3dkmt_device *device, struct drm_lima_get_param *param)
{
   if (param->pad)
      return EINVAL;

   switch (param->param) {
   case DRM_LIMA_PARAM_GPU_ID:
      param->value = DRM_LIMA_PARAM_GPU_ID_MALI450;
      return 0;
   case DRM_LIMA_PARAM_NUM_PP:
      param->value = device->info.PpCount < LIMA_D3DKMT_MAX_PP ? device->info.PpCount : LIMA_D3DKMT_MAX_PP;
      return 0;
   case DRM_LIMA_PARAM_GP_VERSION:
      param->value = device->info.GpVersion;
      return 0;
   case DRM_LIMA_PARAM_PP_VERSION:
      param->value = device->info.PpVersion;
      return 0;
   }
   return EINVAL;
}

static int
ioctl_gem_create(struct lima_d3dkmt_device *device, struct drm_lima_gem_create *req)
{
   struct lima_d3dkmt_bo *bo;
   uint32_t handle, size, va;
   M450KMT_STATUS kmt_status;

   if (req->pad || !req->size || (req->flags & ~LIMA_BO_FLAG_HEAP))
      return EINVAL;
   if (req->size > UINT32_MAX - (LIMA_VA_PAGE - 1))
      return ENOMEM;
   size = (req->size + LIMA_VA_PAGE - 1) & ~(LIMA_VA_PAGE - 1);

   mtx_lock(&device->lock);
   handle = bo_alloc_handle(device);
   if (!handle) {
      fprintf(stderr, "lima d3dkmt: gem_create %u bytes: out of BO handles\n", size);
      mtx_unlock(&device->lock);
      return ENOMEM;
   }
   bo = &device->bos[handle - 1];

   va = lima_va_alloc(&device->va, size);
   if (!va) {
      fprintf(stderr, "lima d3dkmt: gem_create %u bytes: out of GPU virtual address space\n", size);
      mtx_unlock(&device->lock);
      return ENOMEM;
   }
   if (device->pending.active && !device->pending.open && !device->pending.consumed) {
      struct lima_d3dkmt_pending *p = &device->pending;

      if (!M450KMT_OK(m450kmt_bo_create_runtime(device->kmt, p->runtime_resource,
                                                p->has_surface ? &p->surface : NULL, size,
                                                p->data_size ? p->data : NULL, p->data_size, &bo->kmt))) {
         lima_va_free(&device->va, va, size);
         mtx_unlock(&device->lock);
         return ENOMEM;
      }
      p->consumed = true;
   } else if (!M450KMT_OK(kmt_status = m450kmt_bo_create(device->kmt, size, &bo->kmt))) {
      fprintf(stderr, "lima d3dkmt: gem_create %u bytes: kernel allocation failed 0x%08x\n", size, (unsigned)kmt_status);
      lima_va_free(&device->va, va, size);
      mtx_unlock(&device->lock);
      return ENOMEM;
   }

   bo->used = true;
   bo->va = va;
   bo->size = size;
   bo->flags = req->flags;
   bo->persistent = !device->ctx_seen;
   bo->mapped = false;
   bo->last_access = 0;
   bo->last_write = 0;
   mtx_unlock(&device->lock);

   req->size = size;
   req->handle = handle;
   return 0;
}

/* Only the runtime-opened allocation of a pending open window can be opened; the name is not looked up. */
static int
ioctl_gem_open(struct lima_d3dkmt_device *device, struct drm_gem_open *req)
{
   struct lima_d3dkmt_pending *p = &device->pending;
   struct lima_d3dkmt_bo *bo;
   uint32_t handle, size, va;

   mtx_lock(&device->lock);
   if (!device->runtime || !p->active || !p->open || p->consumed || !req->name ||
       p->size > UINT32_MAX - (LIMA_VA_PAGE - 1)) {
      mtx_unlock(&device->lock);
      return ENOENT;
   }
   size = (p->size + LIMA_VA_PAGE - 1) & ~(LIMA_VA_PAGE - 1);
   handle = bo_alloc_handle(device);
   if (!handle) {
      mtx_unlock(&device->lock);
      return ENOMEM;
   }
   bo = &device->bos[handle - 1];
   va = lima_va_alloc(&device->va, size);
   if (!va) {
      mtx_unlock(&device->lock);
      return ENOMEM;
   }
   if (!M450KMT_OK(m450kmt_bo_adopt_runtime(device->kmt, p->runtime_resource, p->allocation, p->size, &bo->kmt))) {
      lima_va_free(&device->va, va, size);
      mtx_unlock(&device->lock);
      return EINVAL;
   }
   p->consumed = true;
   bo->used = true;
   bo->va = va;
   bo->size = size;
   bo->flags = 0;
   bo->mapped = false;
   bo->last_access = 0;
   bo->last_write = 0;
   mtx_unlock(&device->lock);

   req->handle = handle;
   req->size = p->size;
   return 0;
}

static int
ioctl_gem_info(struct lima_d3dkmt_device *device, struct drm_lima_gem_info *req)
{
   struct lima_d3dkmt_bo *bo;
   int error = 0;

   mtx_lock(&device->lock);
   bo = bo_lookup(device, req->handle);
   if (bo) {
      req->va = bo->va;
      req->offset = (uint64_t)req->handle << 12;
   } else {
      error = ENOENT;
   }
   mtx_unlock(&device->lock);
   return error;
}

static int
ioctl_gem_close(struct lima_d3dkmt_device *device, const struct drm_gem_close *req)
{
   struct lima_d3dkmt_bo *bo;
   int error = 0;

   mtx_lock(&device->lock);
   bo = bo_lookup(device, req->handle);
   if (bo)
      bo_release_locked(device, bo);
   else
      error = ENOENT;
   mtx_unlock(&device->lock);
   return error;
}

static int
ioctl_gem_wait(struct lima_d3dkmt_device *device, const struct drm_lima_gem_wait *req)
{
   struct lima_d3dkmt_bo *bo;
   uint64_t seq;

   if (!(req->op & (LIMA_GEM_WAIT_READ | LIMA_GEM_WAIT_WRITE)) ||
       (req->op & ~(LIMA_GEM_WAIT_READ | LIMA_GEM_WAIT_WRITE)))
      return EINVAL;

   mtx_lock(&device->lock);
   bo = bo_lookup(device, req->handle);
   if (!bo) {
      mtx_unlock(&device->lock);
      return ENOENT;
   }
   seq = (req->op & LIMA_GEM_WAIT_WRITE) ? bo->last_access : bo->last_write;
   mtx_unlock(&device->lock);

   switch (device_wait_seq(device, seq, req->timeout_ns)) {
   case 0:
      return 0;
   case -ETIME:
      return req->timeout_ns == 0 ? EBUSY : ETIMEDOUT;
   }
   return EIO;
}

static int
ioctl_ctx(struct lima_d3dkmt_device *device, uint32_t *id, bool create)
{
   int error = 0;

   mtx_lock(&device->lock);
   if (create) {
      error = ENOMEM;
      for (uint32_t i = 0; i < LIMA_D3DKMT_MAX_CTX; i++) {
         if (!device->ctx_used[i]) {
            device->ctx_used[i] = true;
            device->ctx_seen = true;
            *id = i + 1;
            error = 0;
            break;
         }
      }
   } else if (*id && *id <= LIMA_D3DKMT_MAX_CTX && device->ctx_used[*id - 1]) {
      device->ctx_used[*id - 1] = false;
   } else {
      error = ENOENT;
   }
   mtx_unlock(&device->lock);
   return error;
}

static int
syncobj_seq(struct lima_d3dkmt_device *device, uint32_t handle, uint64_t *seq)
{
   int result = -ENOENT;

   mtx_lock(&device->lock);
   if (handle && handle <= LIMA_D3DKMT_MAX_SYNCOBJ && device->syncobjs[handle - 1].used) {
      *seq = device->syncobjs[handle - 1].seq;
      result = 0;
   }
   mtx_unlock(&device->lock);
   return result;
}

static int
submit_locked(struct lima_d3dkmt_device *device, const struct drm_lima_gem_submit *req,
              const struct drm_lima_gem_submit_bo *bos, const void *frame)
{
   M450KMT_MAP maps[M450PACK_MAX_MAPPINGS];
   struct lima_d3dkmt_syncobj *out = NULL;
   uint64_t seq = device->seq + 1;
   const M450KMT_BO *fence = &device->fences[seq % LIMA_D3DKMT_FENCE_SLOTS];
   M450KMT_STATUS status;
   uint32_t nr_maps;

   if (req->out_sync) {
      if (req->out_sync > LIMA_D3DKMT_MAX_SYNCOBJ || !device->syncobjs[req->out_sync - 1].used)
         return ENOENT;
      out = &device->syncobjs[req->out_sync - 1];
   }

   for (uint32_t i = 0; i < req->nr_bos; i++) {
      struct lima_d3dkmt_bo *bo = bo_lookup(device, bos[i].handle);

      if (!bo || (bos[i].flags & ~(LIMA_SUBMIT_BO_READ | LIMA_SUBMIT_BO_WRITE)))
         return EINVAL;
      for (uint32_t j = 0; j < i; j++)
         if (bos[j].handle == bos[i].handle)
            return EINVAL;

      maps[i].Bo = &bo->kmt;
      maps[i].Flags = M450PACK_MAP_READ | ((bos[i].flags & LIMA_SUBMIT_BO_WRITE) ? M450PACK_MAP_WRITE : 0);
      maps[i].GpuVa = bo->va;
      maps[i].Offset = 0;
      maps[i].Size = bo->size;
   }

   nr_maps = req->nr_bos;
   for (uint32_t b = 0; b < device->bo_count && nr_maps < M450PACK_MAX_MAPPINGS; b++) {
      struct lima_d3dkmt_bo *bo = &device->bos[b];
      bool listed = false;

      /* Linux keeps every BO of a context mapped in its GPU VM, and lima relies on it: the PP reads the depth buffer
       * and the GP reads pp_buffer without either being listed. Map every live BO read-only next to the listed ones. */
      if (!bo->used)
         continue;
      for (uint32_t i = 0; i < req->nr_bos; i++)
         listed |= bos[i].handle == b + 1;
      if (listed)
         continue;
      maps[nr_maps].Bo = &bo->kmt;
      maps[nr_maps].Flags = M450PACK_MAP_READ;
      maps[nr_maps].GpuVa = bo->va;
      maps[nr_maps].Offset = 0;
      maps[nr_maps].Size = bo->size;
      nr_maps++;
   }

   if (req->pipe == LIMA_PIPE_GP) {
      const struct drm_lima_gp_frame *gp = frame;
      M450PACK_GP_JOB job = {0};

      memcpy(job.Regs, gp->frame, sizeof(job.Regs));
      job.RunVs = job.Regs[M450PACK_GP_VS_START] != job.Regs[M450PACK_GP_VS_END];
      job.RunPlbu = job.Regs[M450PACK_GP_PLBU_START] != job.Regs[M450PACK_GP_PLBU_END];
      if (!job.RunVs && !job.RunPlbu) {
         if (out)
            out->seq = device->seq;
         return 0;
      }
      status = m450kmt_submit_gp(device->kmt, &job, maps, nr_maps, fence);
   } else {
      const struct drm_lima_m450_pp_frame *pp = frame;
      M450PACK_PP_JOB job = {0};
      uint32_t max_pp = device->info.PpCount < LIMA_D3DKMT_MAX_PP ? device->info.PpCount : LIMA_D3DKMT_MAX_PP;

      if (pp->use_dlbu)
         return ENOSYS;
      if (!pp->num_pp || pp->num_pp > max_pp)
         return EINVAL;

      job.PpCount = pp->num_pp;
      if (getenv("LIMA_D3DKMT_FLIPDBG")) {
         static int logged;
         if (logged++ < 3) {
            FILE *lf = fopen("C:\\Windows\\Temp\\ppdbg.txt", "a");
            if (lf) {
               fprintf(lf, "pp job: num_pp %u, device PpCount %u\n", pp->num_pp, (unsigned)device->info.PpCount);
               fclose(lf);
            }
         }
      }
      memcpy(job.Frame, pp->frame, sizeof(job.Frame));
      memcpy(job.Wb, pp->wb, sizeof(job.Wb));
      for (uint32_t i = 0; i < pp->num_pp; i++) {
         job.PlbuArray[i] = pp->plbu_array_address[i];
         job.Stack[i] = pp->fragment_stack_address[i];
      }
      status = m450kmt_submit_pp(device->kmt, &job, maps, nr_maps, fence);
   }

   if (!M450KMT_OK(status))
      return EIO;

   device->seq = seq;
   for (uint32_t i = 0; i < req->nr_bos; i++) {
      struct lima_d3dkmt_bo *bo = bo_lookup(device, bos[i].handle);

      bo->last_access = seq;
      if (bos[i].flags & LIMA_SUBMIT_BO_WRITE)
         bo->last_write = seq;
   }
   if (out)
      out->seq = seq;
   return 0;
}

static int
ioctl_gem_submit(struct lima_d3dkmt_device *device, const struct drm_lima_gem_submit *req)
{
   struct drm_lima_gem_submit_bo bos[M450PACK_MAX_MAPPINGS];
   union {
      struct drm_lima_gp_frame gp;
      struct drm_lima_m450_pp_frame pp;
   } frame;
   size_t frame_size;
   int error;

   if (req->pipe != LIMA_PIPE_GP && req->pipe != LIMA_PIPE_PP)
      return EINVAL;
   frame_size = req->pipe == LIMA_PIPE_GP ? sizeof(frame.gp) : sizeof(frame.pp);
   if (req->frame_size != frame_size || !req->frame)
      return EINVAL;
   if (req->nr_bos > M450PACK_MAX_MAPPINGS || (req->nr_bos && !req->bos))
      return ENOSPC;

   for (unsigned i = 0; i < (unsigned)(sizeof(req->in_sync) / sizeof(req->in_sync[0])); i++) {
      uint64_t seq;

      if (!req->in_sync[i])
         continue;
      error = syncobj_seq(device, req->in_sync[i], &seq);
      if (!error)
         error = device_wait_seq(device, seq, INT64_MAX);
      if (error)
         return -error;
   }

   memcpy(&frame, (const void *)(uintptr_t)req->frame, frame_size);
   if (req->nr_bos)
      memcpy(bos, (const void *)(uintptr_t)req->bos, req->nr_bos * sizeof(bos[0]));

   {
      uint32_t ctx = req->ctx;

      if (!ctx || ctx > LIMA_D3DKMT_MAX_CTX)
         return ENOENT;
      mtx_lock(&device->lock);
      error = device->ctx_used[ctx - 1] ? submit_locked(device, req, bos, &frame) : ENOENT;
      mtx_unlock(&device->lock);
   }
   return error;
}

/* LIMA_D3DKMT_PROF=1: every 200 submits append the time spent in the kernel interface to C:\\Windows\\Temp\\lima_prof.txt. */
static struct {
   double submit_ms, wait_ms, other_ms, syncwait_ms;
   unsigned submits, waits, others, syncwaits;
   LARGE_INTEGER window_start;
} prof;

static bool
prof_enabled(void)
{
   static int enabled = -1;

   if (enabled < 0)
      enabled = getenv("LIMA_D3DKMT_PROF") != NULL;
   return enabled == 1;
}

static void
prof_add(unsigned long request, LARGE_INTEGER a, LARGE_INTEGER b, bool is_syncwait)
{
   LARGE_INTEGER f;
   double ms;

   QueryPerformanceFrequency(&f);
   ms = (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart;
   if (is_syncwait) {
      prof.syncwait_ms += ms;
      prof.syncwaits++;
   } else if (request == DRM_IOCTL_LIMA_GEM_SUBMIT) {
      prof.submit_ms += ms;
      prof.submits++;
   } else if (request == DRM_IOCTL_LIMA_GEM_WAIT) {
      prof.wait_ms += ms;
      prof.waits++;
   } else {
      prof.other_ms += ms;
      prof.others++;
   }
   if (!prof.window_start.QuadPart)
      prof.window_start = a;
   if (prof.submits >= 200) {
      FILE *lf = fopen("C:\\Windows\\Temp\\lima_prof.txt", "a");

      if (lf) {
         double total = (b.QuadPart - prof.window_start.QuadPart) * 1000.0 / f.QuadPart;

         fprintf(lf, "window %.0f ms: submit %u x %.3f ms = %.1f, gem_wait %u = %.1f, syncobj_wait %u = %.1f, other %u = %.1f\n",
                 total, prof.submits, prof.submit_ms / prof.submits, prof.submit_ms, prof.waits, prof.wait_ms,
                 prof.syncwaits, prof.syncwait_ms, prof.others, prof.other_ms);
         fclose(lf);
      }
      memset(&prof, 0, sizeof(prof));
   }
}

int
lima_d3dkmt_ioctl(int fd, unsigned long request, void *arg)
{
   LARGE_INTEGER prof_a, prof_b;

   struct lima_d3dkmt_device *device = device_lookup(fd);
   int error;

   if (!device || !arg) {
      errno = device ? EINVAL : EBADF;
      return -1;
   }

   if (prof_enabled())
      QueryPerformanceCounter(&prof_a);
   if (request == DRM_IOCTL_LIMA_GET_PARAM)
      error = ioctl_get_param(device, arg);
   else if (request == DRM_IOCTL_LIMA_GEM_CREATE)
      error = ioctl_gem_create(device, arg);
   else if (request == DRM_IOCTL_LIMA_GEM_INFO)
      error = ioctl_gem_info(device, arg);
   else if (request == DRM_IOCTL_LIMA_GEM_SUBMIT)
      error = ioctl_gem_submit(device, arg);
   else if (request == DRM_IOCTL_LIMA_GEM_WAIT)
      error = ioctl_gem_wait(device, arg);
   else if (request == DRM_IOCTL_LIMA_CTX_CREATE)
      error = ioctl_ctx(device, &((struct drm_lima_ctx_create *)arg)->id, true);
   else if (request == DRM_IOCTL_LIMA_CTX_FREE)
      error = ioctl_ctx(device, &((struct drm_lima_ctx_free *)arg)->id, false);
   else if (request == DRM_IOCTL_GEM_CLOSE)
      error = ioctl_gem_close(device, arg);
   else if (request == DRM_IOCTL_GEM_OPEN)
      error = ioctl_gem_open(device, arg);
   else
      error = ENOSYS;

   if (prof_enabled()) {
      QueryPerformanceCounter(&prof_b);
      prof_add(request, prof_a, prof_b, false);
   }
   if (error) {
      errno = error;
      return -1;
   }
   return 0;
}

int
lima_d3dkmt_syncobj_create(int fd, uint32_t flags, uint32_t *handle)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   int result = -ENOMEM;

   if (!device || !handle)
      return -EINVAL;

   mtx_lock(&device->lock);
   for (uint32_t i = 0; i < LIMA_D3DKMT_MAX_SYNCOBJ; i++) {
      if (!device->syncobjs[i].used) {
         device->syncobjs[i].used = true;
         /* An unsignaled syncobj has no fence until a submit attaches one; waiting on it reads as signaled. */
         device->syncobjs[i].seq = (flags & LIMA_D3DKMT_SYNCOBJ_SIGNALED) ? 0 : device->seq;
         *handle = i + 1;
         result = 0;
         break;
      }
   }
   mtx_unlock(&device->lock);
   return result;
}

int
lima_d3dkmt_syncobj_destroy(int fd, uint32_t handle)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   int result = -ENOENT;

   if (!device)
      return -EINVAL;

   mtx_lock(&device->lock);
   if (handle && handle <= LIMA_D3DKMT_MAX_SYNCOBJ && device->syncobjs[handle - 1].used) {
      memset(&device->syncobjs[handle - 1], 0, sizeof(device->syncobjs[0]));
      result = 0;
   }
   mtx_unlock(&device->lock);
   return result;
}

int
lima_d3dkmt_syncobj_wait(int fd, const uint32_t *handles, unsigned count, int64_t abs_timeout_ns,
                         unsigned flags, uint32_t *first)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   bool wait_all = flags & LIMA_D3DKMT_SYNCOBJ_WAIT_ALL;
   int result = -ETIME;
   LARGE_INTEGER wa, wb;

   if (!device || !handles || !count)
      return -EINVAL;

   if (prof_enabled())
      QueryPerformanceCounter(&wa);
   for (unsigned i = 0; i < count; i++) {
      uint64_t seq;
      int status = syncobj_seq(device, handles[i], &seq);

      if (!status)
         status = device_wait_seq(device, seq, abs_timeout_ns);
      if (prof_enabled()) {
         QueryPerformanceCounter(&wb);
         prof_add(0, wa, wb, true);
      }
      if (status)
         return status;
      if (first && (wait_all ? i + 1 == count : i == 0))
         *first = i;
      result = 0;
      if (!wait_all)
         break;
   }
   return result;
}

static int
sync_file_create(int device_index, uint64_t seq)
{
   int fd = -ENOMEM;

   mtx_lock(&registry_lock);
   for (unsigned i = 0; i < LIMA_D3DKMT_MAX_SYNC_FILES; i++) {
      if (!sync_files[i].used) {
         sync_files[i].used = true;
         sync_files[i].device = device_index;
         sync_files[i].seq = seq;
         fd = LIMA_D3DKMT_SYNC_FD_BASE + i;
         break;
      }
   }
   mtx_unlock(&registry_lock);
   return fd;
}

static bool
sync_file_get(int sync_fd, int *device_index, uint64_t *seq)
{
   bool found = false;

   call_once(&registry_once, registry_init);
   if (sync_fd < LIMA_D3DKMT_SYNC_FD_BASE || sync_fd >= LIMA_D3DKMT_SYNC_FD_BASE + LIMA_D3DKMT_MAX_SYNC_FILES)
      return false;

   mtx_lock(&registry_lock);
   if (sync_files[sync_fd - LIMA_D3DKMT_SYNC_FD_BASE].used) {
      *device_index = sync_files[sync_fd - LIMA_D3DKMT_SYNC_FD_BASE].device;
      *seq = sync_files[sync_fd - LIMA_D3DKMT_SYNC_FD_BASE].seq;
      found = true;
   }
   mtx_unlock(&registry_lock);
   return found;
}

int
lima_d3dkmt_syncobj_import_sync_file(int fd, uint32_t handle, int sync_fd)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   int device_index;
   uint64_t seq;
   int result = -ENOENT;

   if (!device)
      return -EINVAL;
   if (!sync_file_get(sync_fd, &device_index, &seq) || device_index != fd - LIMA_D3DKMT_FD_BASE)
      return -EINVAL;

   mtx_lock(&device->lock);
   if (handle && handle <= LIMA_D3DKMT_MAX_SYNCOBJ && device->syncobjs[handle - 1].used) {
      device->syncobjs[handle - 1].seq = seq;
      result = 0;
   }
   mtx_unlock(&device->lock);
   return result;
}

int
lima_d3dkmt_syncobj_export_sync_file(int fd, uint32_t handle, int *sync_fd)
{
   struct lima_d3dkmt_device *device = device_lookup(fd);
   uint64_t seq;
   int status, file;

   if (!device || !sync_fd)
      return -EINVAL;

   status = syncobj_seq(device, handle, &seq);
   if (status)
      return status;

   file = sync_file_create(fd - LIMA_D3DKMT_FD_BASE, seq);
   if (file < 0)
      return file;
   *sync_fd = file;
   return 0;
}

int
lima_d3dkmt_sync_wait(int sync_fd, int timeout_ms)
{
   struct lima_d3dkmt_device *device;
   int device_index;
   uint64_t seq;
   int64_t abs_timeout;

   if (!sync_file_get(sync_fd, &device_index, &seq)) {
      errno = EINVAL;
      return -1;
   }

   mtx_lock(&registry_lock);
   device = registry[device_index];
   mtx_unlock(&registry_lock);
   if (!device)
      return 0;

   if (timeout_ms < 0)
      abs_timeout = INT64_MAX;
   else if (!timeout_ms)
      abs_timeout = 0;
   else
      abs_timeout = os_time_get_nano() + (int64_t)timeout_ms * 1000000;

   {
      LARGE_INTEGER wa, wb;
      int werr;

      if (prof_enabled())
         QueryPerformanceCounter(&wa);
      werr = device_wait_seq(device, seq, abs_timeout);
      if (prof_enabled()) {
         QueryPerformanceCounter(&wb);
         prof_add(0, wa, wb, true);
      }
      if (werr) {
         errno = ETIME;
         return -1;
      }
   }
   return 0;
}

int
lima_d3dkmt_sync_dup(int sync_fd)
{
   int device_index, file;
   uint64_t seq;

   if (!sync_file_get(sync_fd, &device_index, &seq)) {
      errno = EBADF;
      return -1;
   }
   file = sync_file_create(device_index, seq);
   if (file < 0) {
      errno = EMFILE;
      return -1;
   }
   return file;
}

void
lima_d3dkmt_sync_close(int sync_fd)
{
   call_once(&registry_once, registry_init);
   if (sync_fd < LIMA_D3DKMT_SYNC_FD_BASE || sync_fd >= LIMA_D3DKMT_SYNC_FD_BASE + LIMA_D3DKMT_MAX_SYNC_FILES)
      return;

   mtx_lock(&registry_lock);
   memset(&sync_files[sync_fd - LIMA_D3DKMT_SYNC_FD_BASE], 0, sizeof(sync_files[0]));
   mtx_unlock(&registry_lock);
}

int
lima_d3dkmt_sync_accumulate(const char *name, int *dst_fd, int src_fd)
{
   int device_index, src_device;
   uint64_t seq, src_seq;
   int merged;

   (void)name;
   if (!dst_fd || !sync_file_get(src_fd, &src_device, &src_seq))
      return -1;
   if (*dst_fd < 0) {
      *dst_fd = lima_d3dkmt_sync_dup(src_fd);
      return *dst_fd < 0 ? -1 : 0;
   }
   if (!sync_file_get(*dst_fd, &device_index, &seq))
      return -1;

   /* One in-order queue per device: the later sequence implies the earlier one. */
   merged = sync_file_create(src_device, src_seq > seq || device_index != src_device ? src_seq : seq);
   if (merged < 0)
      return -1;
   lima_d3dkmt_sync_close(*dst_fd);
   *dst_fd = merged;
   return 0;
}
