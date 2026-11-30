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

struct pipe_screen *lima_d3dkmt_screen_create(const struct pipe_screen_config *config);

/* Copies the resource to hdc through a CPU map; the miniport has no scanout path yet. */
void lima_d3dkmt_present(struct pipe_context *ctx, struct pipe_resource *res, void *hdc);

/* Opens the Mali-450 adapter; returns a pseudo file descriptor for the calls below or -1. */
int lima_d3dkmt_open(void);
void lima_d3dkmt_close(int fd);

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
