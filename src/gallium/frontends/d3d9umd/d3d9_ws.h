/*
 * PROJECT:     LiberNT Mali user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 winsys selection: Panfrost (Mali-G31) or Lima (Mali-450, D3D9UMD_LIMA)
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef D3D9_WS_H
#define D3D9_WS_H

#include "frontend/winsys_handle.h"
#include "util/u_math.h"

#ifdef D3D9UMD_LIMA

struct lima_context;
#include "lima/lima_resource.h"
#include "lima_d3dkmt_public.h"

typedef struct lima_d3dkmt_surface d3d9_ws_surface;

#define d3d9_ws_screen_create_umd lima_d3dkmt_screen_create_umd
#define d3d9_ws_runtime_resource_begin lima_d3dkmt_runtime_resource_begin
#define d3d9_ws_runtime_resource_end lima_d3dkmt_runtime_resource_end
#define d3d9_ws_runtime_resource_set_data lima_d3dkmt_runtime_resource_set_data
#define d3d9_ws_parse_resource_private lima_d3dkmt_parse_resource_private
#define d3d9_ws_open_runtime_resource_begin lima_d3dkmt_open_runtime_resource_begin
#define d3d9_ws_resource_allocation lima_d3dkmt_resource_allocation
#define d3d9_ws_present_context lima_d3dkmt_present_context

/* Lima lays out every linear texture with its width rounded up to a 16-pixel tile. */
static inline unsigned
d3d9_ws_pitch(unsigned width, unsigned cpp)
{
   return align(width, 16) * cpp;
}

static inline unsigned
d3d9_ws_stride(struct pipe_resource *res)
{
   return lima_resource(res)->levels[0].stride;
}

/* Lima opens shared BOs by flink name; the winsys adopts the runtime-opened allocation, so the name only has to be unique. */
static inline void
d3d9_ws_open_handle(struct winsys_handle *whandle, uint32_t allocation)
{
   whandle->type = WINSYS_HANDLE_TYPE_SHARED;
   whandle->handle = (HANDLE)(uintptr_t)allocation;
}

#else

#include "pan_resource.h"
#include "panfrost_d3dkmt_public.h"

typedef struct panfrost_d3dkmt_surface d3d9_ws_surface;

#define d3d9_ws_screen_create_umd panfrost_d3dkmt_screen_create_umd
#define d3d9_ws_runtime_resource_begin panfrost_d3dkmt_runtime_resource_begin
#define d3d9_ws_runtime_resource_end panfrost_d3dkmt_runtime_resource_end
#define d3d9_ws_runtime_resource_set_data panfrost_d3dkmt_runtime_resource_set_data
#define d3d9_ws_parse_resource_private panfrost_d3dkmt_parse_resource_private
#define d3d9_ws_open_runtime_resource_begin panfrost_d3dkmt_open_runtime_resource_begin
#define d3d9_ws_resource_allocation panfrost_d3dkmt_resource_allocation
#define d3d9_ws_present_context panfrost_d3dkmt_present_context

static inline unsigned
d3d9_ws_pitch(unsigned width, unsigned cpp)
{
   return align(width * cpp, 64);
}

static inline unsigned
d3d9_ws_stride(struct pipe_resource *res)
{
   return pan_resource(res)->plane.layout.slices[0].tiled_or_linear.row_stride_B;
}

/* The runtime-mode kmod ignores the value and adopts the opened allocation. */
static inline void
d3d9_ws_open_handle(struct winsys_handle *whandle, uint32_t allocation)
{
   (void)allocation;
   whandle->type = WINSYS_HANDLE_TYPE_FD;
   whandle->handle = (HANDLE)(uintptr_t)1;
}

#endif

#endif
