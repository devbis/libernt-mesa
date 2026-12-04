/*
 * PROJECT:     LiberNT Mali-450 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Lima Gallium winsys entry points over the Mali-450 D3DKMT transport
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef LIMA_D3DKMT_PUBLIC_H
#define LIMA_D3DKMT_PUBLIC_H

#include <stdbool.h>
#include <stdint.h>

struct pipe_screen;
struct pipe_screen_config;
struct pipe_context;
struct pipe_resource;

/* Lets lima create desktop-sized display targets linear when LIMA_D3DKMT_FLIP=1 (called once per screen). */
void lima_d3dkmt_install_flip_hook(void);

struct pipe_screen *lima_d3dkmt_screen_create(const struct pipe_screen_config *config);

/* Copies the resource to hdc through a CPU map; the miniport has no scanout path yet. */
void lima_d3dkmt_present(struct pipe_context *ctx, struct pipe_resource *res, void *hdc);

/* Linear 2D surface description for a resource the miniport must be able to present. */
struct lima_d3dkmt_surface
{
   uint32_t width;
   uint32_t height;
   uint32_t pitch;
   uint32_t bits_per_pixel;
   uint32_t d3d_format;
   bool primary;
   uint32_t vidpn_source_id;
};

/* D3D9 user-mode driver screen; kernel access goes through the runtime callbacks (D3DDDI_DEVICECALLBACKS). */
struct pipe_screen *lima_d3dkmt_screen_create_umd(void *adapter, void *device, const void *callbacks);

/* The BO created by resource_create between begin and end backs runtime_resource. surface may be NULL. */
bool lima_d3dkmt_runtime_resource_begin(struct pipe_screen *screen, void *runtime_resource,
                                        const struct lima_d3dkmt_surface *surface);
/* Returns whether a BO consumed the window. */
bool lima_d3dkmt_runtime_resource_end(struct pipe_screen *screen);
/* Between begin and the BO's creation: resource-level data (at most 64 bytes) for OpenResource elsewhere. */
bool lima_d3dkmt_runtime_resource_set_data(struct pipe_screen *screen, const void *data, uint32_t size);
/* Reads the resource-level private data OpenResource hands over; yields the BO size to adopt and the creator's data. */
bool lima_d3dkmt_parse_resource_private(const void *private_data, uint32_t private_size, uint32_t *bo_size,
                                        const void **data, uint32_t *data_size);
/* The BO imported by resource_from_handle between begin and end adopts the runtime-opened allocation. */
bool lima_d3dkmt_open_runtime_resource_begin(struct pipe_screen *screen, void *runtime_resource, uint32_t allocation,
                                             uint32_t size);
uint32_t lima_d3dkmt_resource_allocation(struct pipe_screen *screen, struct pipe_resource *resource);
/* After rotation resources[i] owns the BO now named runtime_resources[i]'s; call before swapping identities. */
bool lima_d3dkmt_rebind_runtime_resources(struct pipe_screen *screen, struct pipe_resource *const *resources,
                                          void *const *runtime_resources, unsigned count);
void *lima_d3dkmt_present_context(struct pipe_screen *screen);

/* Opens the Mali-450 adapter; returns a pseudo file descriptor for the calls below or -1. */
int lima_d3dkmt_open(void);
/* Runtime mode over D3DDDI_DEVICECALLBACKS; GEM_CREATE and GEM_OPEN honour the runtime windows below. */
int lima_d3dkmt_open_umd(void *adapter, void *device, const void *callbacks);
void lima_d3dkmt_close(int fd);

bool lima_d3dkmt_runtime_begin(int fd, void *runtime_resource, const struct lima_d3dkmt_surface *surface);
bool lima_d3dkmt_runtime_set_data(int fd, const void *data, uint32_t size);
bool lima_d3dkmt_runtime_open_begin(int fd, void *runtime_resource, uint32_t allocation, uint32_t size);
bool lima_d3dkmt_runtime_end(int fd);
uint32_t lima_d3dkmt_bo_allocation(int fd, uint32_t handle);
int lima_d3dkmt_flip(int fd, uint32_t handle, uint32_t pitch, uint32_t width, uint32_t height, bool restore);
int lima_d3dkmt_overlay(int fd, uint32_t handle, uint32_t pitch, uint32_t width, uint32_t height, uint32_t x, uint32_t y,
                        bool off);
bool lima_d3dkmt_rebind(int fd, const uint32_t *handles, void *const *runtime_resources, unsigned count);
void *lima_d3dkmt_runtime_context(int fd);

/* Decodes the drm_lima_* requests lima issues through drmIoctl; returns -1 and sets errno on failure. */
int lima_d3dkmt_ioctl(int fd, unsigned long request, void *arg);

void *lima_d3dkmt_bo_map(int fd, uint32_t handle);
void lima_d3dkmt_bo_unmap(int fd, uint32_t handle);

/* Syncobjs and sync files are sequence numbers of this device; all return 0 or a negative errno. */
int lima_d3dkmt_syncobj_create(int fd, uint32_t flags, uint32_t *handle);
int lima_d3dkmt_syncobj_destroy(int fd, uint32_t handle);
int lima_d3dkmt_syncobj_wait(int fd, const uint32_t *handles, unsigned count, int64_t abs_timeout_ns,
                             unsigned flags, uint32_t *first);
int lima_d3dkmt_syncobj_import_sync_file(int fd, uint32_t handle, int sync_fd);
int lima_d3dkmt_syncobj_export_sync_file(int fd, uint32_t handle, int *sync_fd);

int lima_d3dkmt_sync_wait(int sync_fd, int timeout_ms);
int lima_d3dkmt_sync_dup(int sync_fd);
void lima_d3dkmt_sync_close(int sync_fd);
int lima_d3dkmt_sync_accumulate(const char *name, int *dst_fd, int src_fd);

#endif
