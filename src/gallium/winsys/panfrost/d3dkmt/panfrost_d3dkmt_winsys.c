/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Panfrost Gallium screen creation over the Mali WDDM miniport
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <windows.h>

#include "panfrost_d3dkmt_public.h"
#include "pipe/p_context.h"
#include "pipe/p_state.h"
#include "util/format/u_format.h"
#include "util/u_inlines.h"
#include "util/driconf.h"
#include "util/xmlconfig.h"
#include "malikmt.h"
#include "pan_d3dkmt_kmod.h"
#include "pan_public.h"
#include "pan_device.h"
#include "pan_resource.h"
#include "pan_util.h"

static const driOptionDescription panfrost_d3dkmt_driconf[] = {
#include "panfrost/driinfo_panfrost.h"
};

/* The screen queries its driconf options while it is created, so a NULL config gets the defaults. */
static struct pipe_screen *
panfrost_d3dkmt_create(struct pan_kmod_dev *kmod_dev, const struct pipe_screen_config *config)
{
   struct pipe_screen_config defaults = {0};
   driOptionCache info = {0}, options = {0};
   struct pipe_screen *screen;

   if (!config) {
      driParseOptionInfo(&info, panfrost_d3dkmt_driconf, ARRAY_SIZE(panfrost_d3dkmt_driconf));
      defaults.options = &options;
      defaults.options_info = &info;
      config = &defaults;
   }
   screen = panfrost_create_screen_kmod(kmod_dev, config);
   if (config == &defaults) {
      driDestroyOptionCache(&options);
      driDestroyOptionInfo(&info);
   }
   return screen;
}

struct pipe_screen *
panfrost_d3dkmt_screen_create(const struct pipe_screen_config *config)
{
   struct pan_kmod_dev *kmod_dev;

   /*
    * Panfrost reports GLSL 330 (OpenGL 3.3) only with its "gl3" debug flag, and reads the flag while the screen is
    * created. The OpenGL ICD wants 3.3, so enable it unless the user chose PAN_MESA_DEBUG explicitly.
    */
   if (!getenv("PAN_MESA_DEBUG"))
      _putenv_s("PAN_MESA_DEBUG", "gl3");

   kmod_dev = pan_d3dkmt_kmod_dev_create(NULL);

   if (!kmod_dev)
      return NULL;

   return panfrost_d3dkmt_create(kmod_dev, config);
}

static struct pan_kmod_dev *
panfrost_d3dkmt_kmod(struct pipe_screen *screen)
{
   return pan_device(screen)->kmod.dev;
}

struct pipe_screen *
panfrost_d3dkmt_screen_create_umd(void *adapter, void *device, const void *callbacks)
{
   struct pan_kmod_dev *kmod_dev = pan_d3dkmt_kmod_dev_create_umd(adapter, device, callbacks);
   struct pipe_screen *screen;

   if (!kmod_dev)
      return NULL;

   screen = panfrost_d3dkmt_create(kmod_dev, NULL);
   /* A cached BO would keep a destroyed runtime resource's allocation alive. */
   if (screen)
      pan_device(screen)->debug |= PAN_DBG_NO_CACHE;
   return screen;
}

bool
panfrost_d3dkmt_runtime_resource_begin(struct pipe_screen *screen, void *runtime_resource,
                                       const struct panfrost_d3dkmt_surface *surface)
{
   struct pan_d3dkmt_surface kmod_surface;

   if (!screen || !runtime_resource)
      return false;
   if (!surface)
      return pan_d3dkmt_kmod_runtime_begin(panfrost_d3dkmt_kmod(screen), runtime_resource, NULL);

   kmod_surface.width = surface->width;
   kmod_surface.height = surface->height;
   kmod_surface.pitch = surface->pitch;
   kmod_surface.bits_per_pixel = surface->bits_per_pixel;
   kmod_surface.d3d_format = surface->d3d_format;
   kmod_surface.primary = surface->primary;
   kmod_surface.vidpn_source_id = surface->vidpn_source_id;
   return pan_d3dkmt_kmod_runtime_begin(panfrost_d3dkmt_kmod(screen), runtime_resource, &kmod_surface);
}

bool
panfrost_d3dkmt_runtime_resource_end(struct pipe_screen *screen)
{
   return pan_d3dkmt_kmod_runtime_end(panfrost_d3dkmt_kmod(screen));
}

bool
panfrost_d3dkmt_runtime_resource_set_data(struct pipe_screen *screen, const void *data, uint32_t size)
{
   return screen && pan_d3dkmt_kmod_runtime_set_data(panfrost_d3dkmt_kmod(screen), data, size);
}

bool
panfrost_d3dkmt_parse_resource_private(const void *private_data, uint32_t private_size, uint32_t *bo_size,
                                       const void **data, uint32_t *data_size)
{
   return MALIKMT_OK(malikmt_resource_parse(private_data, private_size, bo_size, data, data_size));
}

bool
panfrost_d3dkmt_open_runtime_resource_begin(struct pipe_screen *screen, void *runtime_resource, uint32_t allocation,
                                            uint32_t size)
{
   return screen && pan_d3dkmt_kmod_runtime_open_begin(panfrost_d3dkmt_kmod(screen), runtime_resource, allocation,
                                                       size);
}

uint32_t
panfrost_d3dkmt_resource_allocation(struct pipe_screen *screen, struct pipe_resource *resource)
{
   struct panfrost_resource *rsc = pan_resource(resource);

   if (!screen || !rsc->bo || !rsc->bo->kmod_bo)
      return 0;
   return pan_d3dkmt_kmod_bo_allocation(rsc->bo->kmod_bo);
}

bool
panfrost_d3dkmt_rebind_runtime_resources(struct pipe_screen *screen, struct pipe_resource *const *resources,
                                         void *const *runtime_resources, unsigned count)
{
   struct pan_kmod_bo *bos[16];

   if (!screen || !resources || !runtime_resources || count < 2 || count > 16)
      return false;

   for (unsigned i = 0; i < count; i++) {
      struct panfrost_resource *source = pan_resource(resources[(i + 1) % count]);

      if (!source->bo || !source->bo->kmod_bo || !runtime_resources[i])
         return false;
      bos[i] = source->bo->kmod_bo;
   }
   return pan_d3dkmt_kmod_rebind(panfrost_d3dkmt_kmod(screen), bos, runtime_resources, count);
}

/* Same layout as struct mali_shared_blob in targets/d3d10umd/d3d10_panfrost.c: what malid3d.dll's OpenResource reads back. */
struct panfrost_shared_blob {
   uint32_t version;
   uint32_t dimension;
   uint32_t usage;
   uint32_t bind_flags;
   uint32_t misc_flags;
   uint32_t format;
   uint32_t width;
   uint32_t height;
   uint32_t pitch;
};

#define PAN_SHARED_BLOB_VERSION        1
#define PAN_DDI_RESOURCE_TEXTURE2D     3
#define PAN_DDI_BIND_SHADER_RESOURCE   0x08
#define PAN_DDI_BIND_RENDER_TARGET     0x20
#define PAN_DDI_RESOURCE_MISC_SHARED   0x02
#define PAN_DXGI_B8G8R8A8_UNORM        87
#define PAN_SHARED_PITCH_ALIGN         64

struct pipe_resource *
panfrost_d3dkmt_create_shared_texture(struct pipe_screen *screen, const struct pipe_resource *templ,
                                      uint32_t *global_share)
{
   struct panfrost_shared_blob blob = {0};
   struct pipe_resource layout;
   struct pipe_resource *resource;
   struct pan_kmod_dev *kmod;
   uint32_t pitch;
   bool consumed;

   if (global_share)
      *global_share = 0;
   if (!screen || !templ || !global_share || templ->target != PIPE_TEXTURE_2D ||
       (templ->format != PIPE_FORMAT_B8G8R8A8_UNORM && templ->format != PIPE_FORMAT_B8G8R8X8_UNORM) ||
       templ->last_level || templ->array_size != 1 || templ->depth0 != 1 || templ->nr_samples > 1 ||
       !templ->width0 || !templ->height0)
      return NULL;

   kmod = panfrost_d3dkmt_kmod(screen);
   pitch = align(templ->width0 * 4, PAN_SHARED_PITCH_ALIGN);
   blob.version = PAN_SHARED_BLOB_VERSION;
   blob.dimension = PAN_DDI_RESOURCE_TEXTURE2D;
   blob.bind_flags = PAN_DDI_BIND_SHADER_RESOURCE | PAN_DDI_BIND_RENDER_TARGET;
   blob.misc_flags = PAN_DDI_RESOURCE_MISC_SHARED;
   blob.format = PAN_DXGI_B8G8R8A8_UNORM;
   blob.width = templ->width0;
   blob.height = templ->height0;
   blob.pitch = pitch;
   if (!pan_d3dkmt_kmod_share_begin(kmod, templ->width0, templ->height0, &blob, sizeof(blob)))
      return NULL;

   layout = *templ;
   layout.bind &= ~(PIPE_BIND_SCANOUT | PIPE_BIND_CURSOR);
   layout.bind |= PIPE_BIND_LINEAR | PIPE_BIND_SHARED;
   resource = screen->resource_create(screen, &layout);
   consumed = pan_d3dkmt_kmod_runtime_end(kmod);
   if (!resource)
      return NULL;

   /* The description promises a linear layout with this pitch; anything else is unusable for the other side. */
   if (consumed && pan_resource(resource)->bo && pan_resource(resource)->bo->kmod_bo &&
       pan_resource(resource)->plane.layout.slices[0].tiled_or_linear.row_stride_B == pitch)
      *global_share = pan_d3dkmt_kmod_bo_global_share(pan_resource(resource)->bo->kmod_bo);
   if (!*global_share)
      pipe_resource_reference(&resource, NULL);
   return resource;
}

bool
panfrost_d3dkmt_adapter_luid(struct pipe_screen *screen, uint32_t *low, int32_t *high)
{
   return screen && pan_d3dkmt_kmod_adapter_luid(panfrost_d3dkmt_kmod(screen), low, high);
}

void *
panfrost_d3dkmt_present_context(struct pipe_screen *screen)
{
   return screen ? pan_d3dkmt_kmod_present_context(panfrost_d3dkmt_kmod(screen)) : NULL;
}

void
panfrost_d3dkmt_present(struct pipe_context *ctx, struct pipe_resource *res, void *hdc)
{
   struct pipe_transfer *transfer;
   BITMAPINFO bmi = {0};
   uint8_t *map;

   if (!ctx || !res || !hdc || util_format_get_blocksizebits(res->format) != 32)
      return;

   map = pipe_texture_map(ctx, res, 0, 0, PIPE_MAP_READ, 0, 0, res->width0, res->height0, &transfer);
   if (!map)
      return;

   bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
   bmi.bmiHeader.biWidth = transfer->stride / 4;
   bmi.bmiHeader.biHeight = -(LONG)res->height0;
   bmi.bmiHeader.biPlanes = 1;
   bmi.bmiHeader.biBitCount = 32;
   bmi.bmiHeader.biCompression = BI_RGB;

   /*
    * Both SetDIBitsToDevice and StretchDIBits cost 5-8 ms for an 800x600 frame here. A BitBlt from a memory DC holding a
    * DIB section takes the plain surface-to-surface path, so copy the frame into a cached DIB section and blit that.
    */
   {
      static SRWLOCK lock = SRWLOCK_INIT;
      static HDC mem_dc;
      static HBITMAP dib, old_bitmap;
      static uint8_t *dib_bits;
      static unsigned dib_w, dib_h;
      unsigned w = res->width0, h = res->height0, dib_stride = w * 4;
      bool blitted = false;

      AcquireSRWLockExclusive(&lock);
      if (!mem_dc || dib_w != w || dib_h != h) {
         if (dib) {
            SelectObject(mem_dc, old_bitmap);
            DeleteObject(dib);
            dib = NULL;
         }
         if (!mem_dc)
            mem_dc = CreateCompatibleDC((HDC)hdc);
         if (mem_dc) {
            BITMAPINFO dbmi = {0};

            dbmi.bmiHeader.biSize = sizeof(dbmi.bmiHeader);
            dbmi.bmiHeader.biWidth = w;
            dbmi.bmiHeader.biHeight = -(LONG)h;
            dbmi.bmiHeader.biPlanes = 1;
            dbmi.bmiHeader.biBitCount = 32;
            dbmi.bmiHeader.biCompression = BI_RGB;
            dib = CreateDIBSection(mem_dc, &dbmi, DIB_RGB_COLORS, (void **)&dib_bits, NULL, 0);
            if (dib) {
               old_bitmap = SelectObject(mem_dc, dib);
               dib_w = w;
               dib_h = h;
            }
         }
      }
      if (dib && dib_bits) {
         if (transfer->stride == dib_stride) {
            memcpy(dib_bits, map, (size_t)dib_stride * h);
         } else {
            for (unsigned y = 0; y < h; y++)
               memcpy(dib_bits + (size_t)y * dib_stride, map + (size_t)y * transfer->stride, dib_stride);
         }
         blitted = BitBlt((HDC)hdc, 0, 0, w, h, mem_dc, 0, 0, SRCCOPY) != 0;
      }
      ReleaseSRWLockExclusive(&lock);
      if (!blitted)
         SetDIBitsToDevice((HDC)hdc, 0, 0, w, h, 0, 0, 0, h, map, &bmi, DIB_RGB_COLORS);
   }
   pipe_texture_unmap(ctx, transfer);
}
