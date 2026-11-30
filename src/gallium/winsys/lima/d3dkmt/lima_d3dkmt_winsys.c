/*
 * PROJECT:     LiberNT Mali-450 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Lima Gallium screen creation over the Mali-450 WDDM miniport
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <windows.h>

#include "lima_d3dkmt_public.h"
#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "util/format/u_format.h"
#include "util/u_inlines.h"
#include "util/xmlconfig.h"
#include "lima/lima_screen.h"
#include "lima/lima_resource.h"
#include "lima/lima_bo.h"
#include "m450kmt.h"

/* lima reads no driconf options but parses config files unconditionally, so a NULL config needs an empty one. */
static struct pipe_screen *
lima_d3dkmt_screen_create_fd(int fd, const struct pipe_screen_config *config)
{
   struct pipe_screen_config empty = {0};
   driOptionCache info = {0}, options = {0};
   struct pipe_screen *screen;

   if (!config) {
      driParseOptionInfo(&info, NULL, 0);
      empty.options = &options;
      empty.options_info = &info;
      config = &empty;
   }
   screen = lima_screen_create(fd, config, NULL);
   if (config == &empty) {
      driDestroyOptionCache(&options);
      driDestroyOptionInfo(&info);
   }
   if (!screen)
      lima_d3dkmt_close(fd);
   return screen;
}

struct pipe_screen *
lima_d3dkmt_screen_create(const struct pipe_screen_config *config)
{
   int fd = lima_d3dkmt_open();

   return fd < 0 ? NULL : lima_d3dkmt_screen_create_fd(fd, config);
}

struct pipe_screen *
lima_d3dkmt_screen_create_umd(void *adapter, void *device, const void *callbacks)
{
   struct pipe_screen *screen;
   int fd = lima_d3dkmt_open_umd(adapter, device, callbacks);

   if (fd < 0)
      return NULL;

   screen = lima_d3dkmt_screen_create_fd(fd, NULL);
   /* A cached BO would keep a destroyed runtime resource's allocation alive and bypass the runtime window.
    * lima_screen_create resets lima_debug from the environment, so this has to follow it. */
   if (screen)
      lima_debug |= LIMA_DEBUG_NO_BO_CACHE;
   return screen;
}

static int
lima_d3dkmt_screen_fd(struct pipe_screen *screen)
{
   return lima_screen(screen)->fd;
}

bool
lima_d3dkmt_runtime_resource_begin(struct pipe_screen *screen, void *runtime_resource,
                                   const struct lima_d3dkmt_surface *surface)
{
   return screen && lima_d3dkmt_runtime_begin(lima_d3dkmt_screen_fd(screen), runtime_resource, surface);
}

bool
lima_d3dkmt_runtime_resource_end(struct pipe_screen *screen)
{
   return screen && lima_d3dkmt_runtime_end(lima_d3dkmt_screen_fd(screen));
}

bool
lima_d3dkmt_runtime_resource_set_data(struct pipe_screen *screen, const void *data, uint32_t size)
{
   return screen && lima_d3dkmt_runtime_set_data(lima_d3dkmt_screen_fd(screen), data, size);
}

bool
lima_d3dkmt_parse_resource_private(const void *private_data, uint32_t private_size, uint32_t *bo_size,
                                   const void **data, uint32_t *data_size)
{
   return M450KMT_OK(m450kmt_resource_parse(private_data, private_size, bo_size, data, data_size));
}

bool
lima_d3dkmt_open_runtime_resource_begin(struct pipe_screen *screen, void *runtime_resource, uint32_t allocation,
                                        uint32_t size)
{
   return screen && lima_d3dkmt_runtime_open_begin(lima_d3dkmt_screen_fd(screen), runtime_resource, allocation, size);
}

uint32_t
lima_d3dkmt_resource_allocation(struct pipe_screen *screen, struct pipe_resource *resource)
{
   struct lima_resource *res = lima_resource(resource);

   if (!screen || !res->bo)
      return 0;
   return lima_d3dkmt_bo_allocation(lima_d3dkmt_screen_fd(screen), res->bo->handle);
}

bool
lima_d3dkmt_rebind_runtime_resources(struct pipe_screen *screen, struct pipe_resource *const *resources,
                                     void *const *runtime_resources, unsigned count)
{
   uint32_t handles[16];

   if (!screen || !resources || !runtime_resources || count < 2 || count > 16)
      return false;
   for (unsigned i = 0; i < count; i++) {
      struct lima_resource *source = lima_resource(resources[(i + 1) % count]);

      if (!source->bo || !runtime_resources[i])
         return false;
      handles[i] = source->bo->handle;
   }
   return lima_d3dkmt_rebind(lima_d3dkmt_screen_fd(screen), handles, runtime_resources, count);
}

void *
lima_d3dkmt_present_context(struct pipe_screen *screen)
{
   return screen ? lima_d3dkmt_runtime_context(lima_d3dkmt_screen_fd(screen)) : NULL;
}

void
lima_d3dkmt_present(struct pipe_context *ctx, struct pipe_resource *res, void *hdc)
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
