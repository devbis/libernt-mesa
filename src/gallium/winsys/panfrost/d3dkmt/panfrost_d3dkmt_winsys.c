/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Panfrost Gallium screen creation over the Mali WDDM miniport
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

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
   struct pan_kmod_dev *kmod_dev = pan_d3dkmt_kmod_dev_create(NULL);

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

   SetDIBitsToDevice((HDC)hdc, 0, 0, res->width0, res->height0, 0, 0, 0, res->height0, map, &bmi, DIB_RGB_COLORS);
   pipe_texture_unmap(ctx, transfer);
}
