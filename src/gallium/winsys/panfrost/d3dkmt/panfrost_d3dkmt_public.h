/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Panfrost Gallium screen creation over the Mali WDDM miniport
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef PANFROST_D3DKMT_PUBLIC_H
#define PANFROST_D3DKMT_PUBLIC_H

#include <stdbool.h>
#include <stdint.h>

struct pipe_screen;
struct pipe_screen_config;

struct pipe_context;
struct pipe_resource;

struct pipe_screen *
panfrost_d3dkmt_screen_create(const struct pipe_screen_config *config);

/* Copies the resource to the window through GDI; the resource must be 32 bpp BGRA/BGRX. */
void
panfrost_d3dkmt_present(struct pipe_context *ctx, struct pipe_resource *res, void *hdc);

/* Linear 2D surface description for a resource the miniport must be able to present. */
struct panfrost_d3dkmt_surface
{
   uint32_t width;
   uint32_t height;
   uint32_t pitch;
   uint32_t bits_per_pixel;
   uint32_t d3d_format;
   bool primary;
   uint32_t vidpn_source_id;
};

/* Resource-level private data of a shared texture. OpenGL and Direct3D write it, OpenResource of malid3d.dll reads it. */
#define PANFROST_D3DKMT_SHARED_VERSION 2

struct panfrost_d3dkmt_shared_blob
{
   uint32_t version;
   uint32_t dimension;
   uint32_t usage;
   uint32_t bind_flags;
   uint32_t misc_flags;
   uint32_t format;
   uint32_t width;
   uint32_t height;
   uint32_t pitch;
   uint32_t mip_levels;
};

/* D3D10 user-mode driver screen; kernel access goes through the runtime callbacks. */
struct pipe_screen *
panfrost_d3dkmt_screen_create_umd(void *adapter, void *device, const void *callbacks);

/* The BO created by resource_create between begin and end backs runtime_resource. surface may be NULL. */
bool
panfrost_d3dkmt_runtime_resource_begin(struct pipe_screen *screen, void *runtime_resource,
                                       const struct panfrost_d3dkmt_surface *surface);
bool
panfrost_d3dkmt_runtime_resource_end(struct pipe_screen *screen);

/* Between begin and the BO's creation: resource-level data (at most 64 bytes) for OpenResource elsewhere. */
bool
panfrost_d3dkmt_runtime_resource_set_data(struct pipe_screen *screen, const void *data, uint32_t size);

/* Reads the resource-level private data OpenResource hands over; yields the BO size to adopt and the creator's data. */
bool
panfrost_d3dkmt_parse_resource_private(const void *private_data, uint32_t private_size, uint32_t *bo_size,
                                       const void **data, uint32_t *data_size);

/* The BO imported by resource_from_handle between begin and end adopts the runtime-opened allocation. */
bool
panfrost_d3dkmt_open_runtime_resource_begin(struct pipe_screen *screen, void *runtime_resource, uint32_t allocation,
                                            uint32_t size);

uint32_t
panfrost_d3dkmt_resource_allocation(struct pipe_screen *screen, struct pipe_resource *resource);

/* After rotation resources[i] owns the BO now named runtime_resources[i]'s; call before swapping identities. */
bool
panfrost_d3dkmt_rebind_runtime_resources(struct pipe_screen *screen, struct pipe_resource *const *resources,
                                         void *const *runtime_resources, unsigned count);

void *
panfrost_d3dkmt_present_context(struct pipe_screen *screen);

/*
 * A single-sampled BGRA render target DWM (and any D3D11 client on this adapter) can open by its global share: the
 * linear layout and the resource-level description match what the D3D10 UMD (malid3d.dll) writes for a shared texture,
 * so its OpenResource accepts it. Returns NULL if the format or layout is not supported.
 */
struct pipe_resource *
panfrost_d3dkmt_create_shared_texture(struct pipe_screen *screen, const struct pipe_resource *templ,
                                      uint32_t *global_share);

/* The LUID of the Mali adapter the screen renders on. */
bool
panfrost_d3dkmt_adapter_luid(struct pipe_screen *screen, uint32_t *low, int32_t *high);

#endif
