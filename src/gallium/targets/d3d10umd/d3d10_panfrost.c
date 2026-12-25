/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 10 Gallium target for the Mali-G31 adapter, backed by Panfrost
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <windows.h>
#include "winddk_compat.h"
#include <d3dkmthk.h>

#include "drm-uapi/drm_fourcc.h"
#include "frontend/winsys_handle.h"
#include "pipe/p_context.h"
#include "pipe/p_defines.h"
#include "pipe/p_screen.h"
#include "util/format/u_format.h"
#include "util/u_inlines.h"
#include "util/u_math.h"
#include "Resource.h"
#include "pan_resource.h"
#include "panfrost_d3dkmt_public.h"

#define MALI_DXGI_R8G8B8A8_UNORM 28
#define MALI_DXGI_R8G8B8A8_UNORM_SRGB 29
#define MALI_DXGI_B8G8R8A8_UNORM 87
#define MALI_DXGI_B8G8R8X8_UNORM 88
#define MALI_DXGI_B8G8R8A8_UNORM_SRGB 91
#define MALI_PITCH_ALIGN 64
#define MALI_SHARED_VERSION 2

/* Resource-level private data of a shared resource: what OpenResource needs to rebuild the pipe_resource. */
struct mali_shared_blob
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

static bool
mali_shareable(const struct pipe_resource *templ)
{
   return templ->target == PIPE_TEXTURE_2D && templ->array_size == 1 && templ->nr_samples <= 1 &&
          !util_format_is_compressed(templ->format) &&
          !util_format_is_depth_or_stencil(templ->format);
}

struct pipe_screen *d3d10_create_screen(void *adapter, void *device, const void *callbacks);
struct pipe_resource *d3d10_create_resource(struct pipe_screen *screen, const struct pipe_resource *templ,
                                            const D3D10GalliumResourceDesc *desc, void *runtime_resource,
                                            D3DKMT_HANDLE *allocation);
bool d3d10_get_open_resource_desc(const D3D10DDIARG_OPENRESOURCE *open_resource, D3D10GalliumResourceDesc *desc);
struct pipe_resource *d3d10_open_resource(struct pipe_screen *screen, const struct pipe_resource *templ,
                                          const D3D10DDIARG_OPENRESOURCE *open_resource, void *runtime_resource,
                                          D3DKMT_HANDLE *allocation);
void *d3d10_get_present_context(struct pipe_screen *screen);
void d3d10_finish_present(struct pipe_context *pipe);
UINT d3d10_get_pipeline_support_caps(void);
bool d3d10_rotate_resource_identities(struct pipe_context *pipe, struct pipe_resource *const *resources,
                                      void *const *runtime_resources, unsigned count);

BOOL WINAPI MesaControlPresentationTraceROS(const void *request, void *output, ULONG bytes);

BOOL WINAPI
MesaControlPresentationTraceROS(const void *request, void *output, ULONG bytes)
{
   (void)request;
   (void)output;
   (void)bytes;
   return FALSE;
}

struct pipe_screen *
d3d10_create_screen(void *adapter, void *device, const void *callbacks)
{
   return panfrost_d3dkmt_screen_create_umd(adapter, device, callbacks);
}

static bool
mali_d3d_format(UINT dxgi, uint32_t *d3d_format)
{
   switch (dxgi) {
   case MALI_DXGI_B8G8R8A8_UNORM:
   case MALI_DXGI_B8G8R8A8_UNORM_SRGB:
      *d3d_format = D3DDDIFMT_A8R8G8B8;
      return true;
   case MALI_DXGI_B8G8R8X8_UNORM:
      *d3d_format = D3DDDIFMT_X8R8G8B8;
      return true;
   case MALI_DXGI_R8G8B8A8_UNORM:
   case MALI_DXGI_R8G8B8A8_UNORM_SRGB:
      *d3d_format = D3DDDIFMT_A8B8G8R8;
      return true;
   default:
      return false;
   }
}

static bool
mali_wants_surface(const struct pipe_resource *templ, const D3D10GalliumResourceDesc *desc)
{
   return desc->Primary || (templ->bind & (PIPE_BIND_DISPLAY_TARGET | PIPE_BIND_SCANOUT | PIPE_BIND_CURSOR));
}

struct pipe_resource *
d3d10_create_resource(struct pipe_screen *screen, const struct pipe_resource *templ,
                      const D3D10GalliumResourceDesc *desc, void *runtime_resource, D3DKMT_HANDLE *allocation)
{
   struct panfrost_d3dkmt_surface surface;
   struct panfrost_d3dkmt_surface *surface_arg = NULL;
   struct pipe_resource linear_templ;
   struct pipe_resource *resource;
   struct mali_shared_blob blob;
   bool shared = !!(desc->MiscFlags & D3D10_DDI_RESOURCE_MISC_SHARED);
   uint32_t pitch = 0;
   bool consumed;

   if (allocation)
      *allocation = 0;
   if (!screen || !templ || !desc || !runtime_resource)
      return NULL;

   linear_templ = *templ;
   if (shared) {
      if (!mali_shareable(templ))
         return NULL;
      linear_templ.bind |= PIPE_BIND_LINEAR | PIPE_BIND_SHARED;
      pitch = align(templ->width0 * util_format_get_blocksize(templ->format), MALI_PITCH_ALIGN);
      memset(&blob, 0, sizeof(blob));
      blob.version = MALI_SHARED_VERSION;
      blob.dimension = desc->ResourceDimension;
      blob.usage = desc->Usage;
      blob.bind_flags = desc->BindFlags;
      blob.misc_flags = desc->MiscFlags;
      blob.format = desc->Format;
      blob.width = desc->Width;
      blob.height = desc->Height;
      blob.pitch = pitch;
      blob.mip_levels = templ->last_level + 1;
   }
   if (mali_wants_surface(templ, desc)) {
      uint32_t d3d_format;

      if (templ->target != PIPE_TEXTURE_2D || templ->last_level != 0 || templ->array_size != 1 ||
          templ->nr_samples > 1 || !mali_d3d_format(desc->Format, &d3d_format))
         return NULL;

      linear_templ.bind |= PIPE_BIND_LINEAR;
      memset(&surface, 0, sizeof(surface));
      surface.width = desc->Width;
      surface.height = desc->Height;
      surface.bits_per_pixel = 32;
      surface.pitch = align(desc->Width * 4, MALI_PITCH_ALIGN);
      surface.d3d_format = d3d_format;
      surface.primary = desc->Primary != 0;
      surface.vidpn_source_id = desc->Primary ? desc->PrimaryVidPnSourceId : 0;
      surface_arg = &surface;
   }

   if (!panfrost_d3dkmt_runtime_resource_begin(screen, runtime_resource, surface_arg))
      return NULL;

   if (shared && !panfrost_d3dkmt_runtime_resource_set_data(screen, &blob, sizeof(blob))) {
      (void)panfrost_d3dkmt_runtime_resource_end(screen);
      return NULL;
   }

   resource = screen->resource_create(screen, &linear_templ);
   consumed = panfrost_d3dkmt_runtime_resource_end(screen);
   if (!resource)
      return NULL;

   if (!consumed ||
       (surface_arg &&
        pan_resource(resource)->plane.layout.slices[0].tiled_or_linear.row_stride_B != surface.pitch) ||
       (shared && pan_resource(resource)->plane.layout.slices[0].tiled_or_linear.row_stride_B != pitch)) {
      pipe_resource_reference(&resource, NULL);
      return NULL;
   }

   if (allocation)
      *allocation = panfrost_d3dkmt_resource_allocation(screen, resource);
   return resource;
}

static bool
mali_read_shared_blob(const D3D10DDIARG_OPENRESOURCE *open_resource, struct mali_shared_blob *blob, uint32_t *bo_size)
{
   const void *data;
   uint32_t data_size;

   if (!open_resource || open_resource->NumAllocations != 1 || !open_resource->pOpenAllocationInfo ||
       !open_resource->pOpenAllocationInfo[0].hAllocation ||
       !panfrost_d3dkmt_parse_resource_private(open_resource->pPrivateDriverData,
                                               open_resource->PrivateDriverDataSize, bo_size, &data, &data_size) ||
       data_size != sizeof(*blob))
      return false;
   memcpy(blob, data, sizeof(*blob));
   return blob->version == MALI_SHARED_VERSION && blob->dimension == D3D10DDIRESOURCE_TEXTURE2D && blob->width &&
          blob->height && blob->pitch && blob->mip_levels &&
          blob->mip_levels <= util_logbase2(MAX2(blob->width, blob->height)) + 1 &&
          (blob->misc_flags & D3D10_DDI_RESOURCE_MISC_SHARED);
}

bool
d3d10_get_open_resource_desc(const D3D10DDIARG_OPENRESOURCE *open_resource, D3D10GalliumResourceDesc *desc)
{
   struct mali_shared_blob blob;
   uint32_t bo_size;

   if (!desc || !mali_read_shared_blob(open_resource, &blob, &bo_size))
      return false;

   memset(desc, 0, sizeof(*desc));
   desc->ResourceDimension = D3D10DDIRESOURCE_TEXTURE2D;
   desc->Usage = blob.usage;
   desc->BindFlags = blob.bind_flags;
   desc->MiscFlags = blob.misc_flags;
   desc->Format = (DXGI_FORMAT)blob.format;
   desc->SampleDesc.Count = 1;
   desc->MipLevels = blob.mip_levels;
   desc->ArraySize = 1;
   desc->Width = blob.width;
   desc->Height = blob.height;
   desc->Depth = 1;
   return true;
}

struct pipe_resource *
d3d10_open_resource(struct pipe_screen *screen, const struct pipe_resource *templ,
                    const D3D10DDIARG_OPENRESOURCE *open_resource, void *runtime_resource,
                    D3DKMT_HANDLE *allocation)
{
   struct mali_shared_blob blob;
   struct winsys_handle whandle;
   struct pipe_resource open_templ;
   struct pipe_resource *resource;
   uint32_t bo_size;
   bool consumed;

   if (allocation)
      *allocation = 0;
   if (!screen || !templ || !runtime_resource || !mali_read_shared_blob(open_resource, &blob, &bo_size) ||
       !mali_shareable(templ) || templ->width0 != blob.width || templ->height0 != blob.height ||
       templ->last_level + 1 != blob.mip_levels)
      return NULL;

   open_templ = *templ;
   open_templ.bind |= PIPE_BIND_LINEAR | PIPE_BIND_SHARED;
   memset(&whandle, 0, sizeof(whandle));
   whandle.type = WINSYS_HANDLE_TYPE_FD;
   whandle.handle = (HANDLE)(uintptr_t)1; /* The runtime-mode kmod ignores the value and adopts the opened allocation. */
   whandle.modifier = DRM_FORMAT_MOD_LINEAR;
   whandle.stride = blob.pitch;

   if (!panfrost_d3dkmt_open_runtime_resource_begin(screen, runtime_resource,
                                                    open_resource->pOpenAllocationInfo[0].hAllocation, bo_size))
      return NULL;
   resource = screen->resource_from_handle(screen, &open_templ, &whandle, PIPE_HANDLE_USAGE_FRAMEBUFFER_WRITE);
   consumed = panfrost_d3dkmt_runtime_resource_end(screen);
   if (!resource)
      return NULL;

   if (!consumed || pan_resource(resource)->plane.layout.slices[0].tiled_or_linear.row_stride_B != blob.pitch) {
      pipe_resource_reference(&resource, NULL);
      return NULL;
   }

   if (allocation)
      *allocation = open_resource->pOpenAllocationInfo[0].hAllocation;
   return resource;
}

void *
d3d10_get_present_context(struct pipe_screen *screen)
{
   return panfrost_d3dkmt_present_context(screen);
}

void
d3d10_finish_present(struct pipe_context *pipe)
{
   (void)pipe;
}

/* TODO: 10.0 requires geometry shaders, which Panfrost lacks; the DDI has no lower level, so GS creation reports unsupported and draws with a GS bound are skipped. */
UINT
d3d10_get_pipeline_support_caps(void)
{
   return D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11DDI_3DPIPELINELEVEL_10_0) |
          D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11DDI_3DPIPELINELEVEL_10_1);
}

static bool
mali_identity_compatible(const struct panfrost_resource *a, const struct panfrost_resource *b)
{
   const struct pipe_resource *pa = &a->base;
   const struct pipe_resource *pb = &b->base;

   return pa != pb && pa->screen == pb->screen && pa->target == PIPE_TEXTURE_2D && pa->target == pb->target &&
          pa->format == pb->format && pa->width0 == pb->width0 && pa->height0 == pb->height0 &&
          pa->bind == pb->bind && pa->usage == pb->usage && pa->flags == pb->flags && a->bo && b->bo &&
          a->bo != b->bo && a->modifier == b->modifier && !a->afbcp && !b->afbcp && !a->scanout && !b->scanout &&
          !a->shadow_image && !b->shadow_image && !a->separate_stencil && !b->separate_stencil &&
          memcmp(&a->plane.layout, &b->plane.layout, sizeof(a->plane.layout)) == 0;
}

static void
mali_swap_identity(struct panfrost_resource *dst, const struct panfrost_resource *src)
{
   dst->bo = src->bo;
   dst->plane.base = src->plane.base;
   dst->valid = src->valid;
   dst->damage = src->damage;
   dst->constant_stencil = src->constant_stencil;
   dst->owns_label = src->owns_label;
   pan_crc_state_set_ptr(&dst->crc_state, &dst->bo->ptr);
}

bool
d3d10_rotate_resource_identities(struct pipe_context *pipe, struct pipe_resource *const *resources,
                                 void *const *runtime_resources, unsigned count)
{
   struct panfrost_resource first_identity;
   struct panfrost_resource *first;

   if (!pipe || !resources || !runtime_resources || count < 2 || count > 16)
      return false;

   first = pan_resource(resources[0]);
   if (!first || !(resources[0]->bind & PIPE_BIND_DISPLAY_TARGET))
      return false;

   for (unsigned i = 0; i < count; i++) {
      if (!resources[i] || !runtime_resources[i] || resources[i]->screen != pipe->screen)
         return false;
      for (unsigned j = 0; j < i; j++) {
         if (resources[j] == resources[i] || runtime_resources[j] == runtime_resources[i] ||
             !mali_identity_compatible(pan_resource(resources[j]), pan_resource(resources[i])))
            return false;
      }
   }

   pipe->flush(pipe, NULL, 0);
   if (!panfrost_d3dkmt_rebind_runtime_resources(pipe->screen, resources, runtime_resources, count))
      return false;

   first_identity = *first;
   for (unsigned i = 0; i + 1 < count; i++)
      mali_swap_identity(pan_resource(resources[i]), pan_resource(resources[i + 1]));
   mali_swap_identity(pan_resource(resources[count - 1]), &first_identity);
   return true;
}

void
d3d10_destroy_resource(struct pipe_context *pipe,
                       struct pipe_resource *resource);

void
d3d10_destroy_resource(struct pipe_context *pipe,
                       struct pipe_resource *resource)
{
   (void)pipe;
   (void)resource;
}
