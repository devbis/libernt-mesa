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
#include "lima/lima_screen.h"

struct pipe_screen *
lima_d3dkmt_screen_create(const struct pipe_screen_config *config)
{
   struct pipe_screen *screen;
   int fd = lima_d3dkmt_open();

   if (fd < 0)
      return NULL;

   screen = lima_screen_create(fd, config, NULL);
   if (!screen)
      lima_d3dkmt_close(fd);
   return screen;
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
