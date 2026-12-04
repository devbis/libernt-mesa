/*
 * PROJECT:     LiberNT Mali-450 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Lima Gallium screen creation over the Mali-450 WDDM miniport
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <stdio.h>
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
#include "pan_tiling.h"

/* lima_context.h cannot be included next to windows.h (macro clashes), so declare what is needed. */
struct lima_context;
void lima_flush_job_accessing_bo(struct lima_context *ctx, struct lima_bo *bo, bool write);
#define LIMA_D3DKMT_GEM_WAIT_READ 0x01
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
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

   if (fd >= 0)
      lima_d3dkmt_install_flip_hook();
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

/*
 * The render target lives in write-combined (uncached) GPU memory. lima's own transfer reads it pixel by pixel while
 * un-tiling, which is one DRAM round trip per pixel (about 80 ms for 640x480 on the Mali-450 board). Copy the frame
 * first with wide loads into cacheable memory and un-tile from there straight into a persistent DIB section.
 */
static void
copy_from_uncached(void *dst, const void *src, size_t size)
{
#if defined(__aarch64__)
   const uint8_t *s = src;
   uint8_t *d = dst;
   size_t i;

   for (i = 0; i + 64 <= size; i += 64) {
      uint8x16_t a = vld1q_u8(s + i);
      uint8x16_t b = vld1q_u8(s + i + 16);
      uint8x16_t c = vld1q_u8(s + i + 32);
      uint8x16_t e = vld1q_u8(s + i + 48);

      vst1q_u8(d + i, a);
      vst1q_u8(d + i + 16, b);
      vst1q_u8(d + i + 32, c);
      vst1q_u8(d + i + 48, e);
   }
   if (i < size)
      memcpy(d + i, s + i, size - i);
#else
   memcpy(dst, src, size);
#endif
}

/* Set LIMA_D3DKMT_PRESENT_STATS=1 to append per-phase present timings to C:\\Windows\\Temp\\lima_present.txt. */
static bool
present_stats_enabled(void)
{
   static int enabled = -1;

   if (enabled < 0)
      enabled = getenv("LIMA_D3DKMT_PRESENT_STATS") != NULL;
   return enabled != 0;
}

static struct {
   LONG busy;
   HDC mem;
   HBITMAP dib, old;
   void *bits;
   uint32_t width, height;
   uint8_t *scratch;
   size_t scratch_size;
} present_cache;

static bool
present_fast(struct pipe_context *ctx, struct pipe_resource *res, void *hdc, double *copy_ms, double *detile_ms,
             double *blit_ms)
{
   struct lima_resource *lres = lima_resource(res);
   struct lima_context *lctx = (struct lima_context *)ctx;
   LARGE_INTEGER t0, t1, t2, t3, freq;
   uint32_t row_stride, rows;
   size_t size;
   const uint8_t *map;
   bool ok = false;

   if (!lres->tiled || !lres->bo ||
       (res->format != PIPE_FORMAT_B8G8R8A8_UNORM && res->format != PIPE_FORMAT_B8G8R8X8_UNORM))
      return false;
   if (InterlockedCompareExchange(&present_cache.busy, 1, 0) != 0)
      return false;

   QueryPerformanceFrequency(&freq);
   QueryPerformanceCounter(&t0);
   lima_flush_job_accessing_bo(lctx, lres->bo, false);
   lima_bo_wait(lres->bo, LIMA_D3DKMT_GEM_WAIT_READ, OS_TIMEOUT_INFINITE);
   map = lima_bo_map(lres->bo);
   if (!map)
      goto out;

   row_stride = lres->levels[0].stride * 16;
   rows = (res->height0 + 15) / 16;
   size = (size_t)row_stride * rows;
   if (size > lres->bo->size)
      goto out;

   if (present_cache.scratch_size < size) {
      free(present_cache.scratch);
      present_cache.scratch = malloc(size);
      present_cache.scratch_size = present_cache.scratch ? size : 0;
      if (!present_cache.scratch)
         goto out;
   }
   if (!present_cache.dib || present_cache.width != res->width0 || present_cache.height != res->height0) {
      BITMAPINFO bmi = {0};

      if (present_cache.dib) {
         SelectObject(present_cache.mem, present_cache.old);
         DeleteObject(present_cache.dib);
         present_cache.dib = NULL;
      }
      if (!present_cache.mem)
         present_cache.mem = CreateCompatibleDC((HDC)hdc);
      if (!present_cache.mem)
         goto out;
      bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
      bmi.bmiHeader.biWidth = res->width0;
      bmi.bmiHeader.biHeight = -(LONG)res->height0;
      bmi.bmiHeader.biPlanes = 1;
      bmi.bmiHeader.biBitCount = 32;
      bmi.bmiHeader.biCompression = BI_RGB;
      present_cache.dib = CreateDIBSection((HDC)hdc, &bmi, DIB_RGB_COLORS, &present_cache.bits, NULL, 0);
      if (!present_cache.dib)
         goto out;
      present_cache.old = SelectObject(present_cache.mem, present_cache.dib);
      present_cache.width = res->width0;
      present_cache.height = res->height0;
   }

   copy_from_uncached(present_cache.scratch, map, size);
   QueryPerformanceCounter(&t1);
   pan_load_tiled_image(present_cache.bits, present_cache.scratch, 0, 0, res->width0, res->height0, res->width0 * 4,
                        row_stride, res->format, PAN_INTERLEAVE_NONE);
   QueryPerformanceCounter(&t2);
   BitBlt((HDC)hdc, 0, 0, res->width0, res->height0, present_cache.mem, 0, 0, SRCCOPY);
   QueryPerformanceCounter(&t3);
   *copy_ms += (t1.QuadPart - t0.QuadPart) * 1000.0 / freq.QuadPart;
   *detile_ms += (t2.QuadPart - t1.QuadPart) * 1000.0 / freq.QuadPart;
   *blit_ms += (t3.QuadPart - t2.QuadPart) * 1000.0 / freq.QuadPart;
   ok = true;

out:
   InterlockedExchange(&present_cache.busy, 0);
   return ok;
}

/*
 * Scanout flip and display overlay (on by default, LIMA_D3DKMT_FLIP=0 turns them off). A display target as large as the desktop is created linear (the hook below), so
 * the display controller can scan it out as it is. Presenting flips the display to the finished buffer and then swaps
 * the buffer objects of the target and a spare of the same size: the next frame is rendered into the buffer that is
 * not on screen, and the queue holds it back until the flip has taken effect. No copy, no blit, no tearing.
 */
extern bool (*lima_display_target_wants_linear)(const struct pipe_resource *templat);

#define FLIP_SLOTS 4

static struct {
   struct {
      struct pipe_resource *owner; /* the target the spare belongs to (not referenced) */
      struct pipe_resource *spare;
   } slot[FLIP_SLOTS]; /* the WGL frontend presents several buffers in turn, each needs its own spare */
   bool failed;
   int enabled; /* -1 unknown */
} flip_state = {{{NULL, NULL}}, false, -1};

static bool
flip_enabled(void)
{
   if (flip_state.enabled < 0) {
      const char *env = getenv("LIMA_D3DKMT_FLIP");

      /* On unless LIMA_D3DKMT_FLIP=0. A refused flip or overlay (no display, odd geometry) falls back to the copy path. */
      flip_state.enabled = !(env && env[0] == '0');
   }
   return flip_state.enabled == 1;
}

static bool
flip_size_matches(unsigned width, unsigned height)
{
   return (int)width == GetSystemMetrics(SM_CXSCREEN) && (int)height == GetSystemMetrics(SM_CYSCREEN);
}

static bool
display_target_wants_linear(const struct pipe_resource *templat)
{
   return flip_enabled() && !flip_state.failed && templat->target == PIPE_TEXTURE_2D &&
          util_format_get_blocksizebits(templat->format) == 32 &&
          (flip_size_matches(templat->width0, templat->height0) ||
           (templat->width0 <= 1920 && templat->height0 <= 1080 && templat->width0 >= 64 && templat->height0 >= 64));
}

void
lima_d3dkmt_install_flip_hook(void)
{
   if (flip_enabled())
      lima_display_target_wants_linear = display_target_wants_linear;
}

static void
flip_dbg(const char *what, int a, int b)
{
   FILE *f;
   if (!getenv("LIMA_D3DKMT_FLIPDBG"))
      return;
   f = fopen("C:\\Windows\\Temp\\flipdbg.txt", "a");
   if (f) {
      fprintf(f, "%s %d %d\n", what, a, b);
      fclose(f);
   }
}

/* Where the client area of the window behind hdc is on the screen; false when it does not lie fully on it. */
static bool
window_rect_on_screen(void *hdc, unsigned width, unsigned height, uint32_t *x, uint32_t *y)
{
   HWND wnd = hdc ? WindowFromDC((HDC)hdc) : NULL;
   POINT origin = {0, 0};

   if (!wnd || !IsWindowVisible(wnd) || IsIconic(wnd) || !ClientToScreen(wnd, &origin))
      return false;
   if (origin.x < 0 || origin.y < 0 || origin.x + (int)width > GetSystemMetrics(SM_CXSCREEN) ||
       origin.y + (int)height > GetSystemMetrics(SM_CYSCREEN))
      return false;
   *x = origin.x;
   *y = origin.y;
   return true;
}

static bool
present_flip(struct pipe_context *ctx, struct pipe_resource *res, void *hdc)
{
   struct pipe_screen *screen = ctx->screen;
   struct lima_resource *target = lima_resource(res);
   struct lima_resource *spare;
   struct lima_bo *bo;

   bool fullscreen = flip_size_matches(res->width0, res->height0);
   uint32_t ox = 0, oy = 0;
   bool on_screen = true;

   if (!fullscreen) {
      LARGE_INTEGER wa, wb, wf;
      static int wn;

      QueryPerformanceCounter(&wa);
      on_screen = window_rect_on_screen(hdc, res->width0, res->height0, &ox, &oy);
      QueryPerformanceCounter(&wb);
      QueryPerformanceFrequency(&wf);
      if (wn++ < 6)
         flip_dbg("window_rect us", (int)((wb.QuadPart - wa.QuadPart) * 1000000 / wf.QuadPart), on_screen);
   }
   if (!flip_enabled() || flip_state.failed || target->tiled || !target->bo || res->target != PIPE_TEXTURE_2D ||
       !on_screen) {
      flip_dbg("reject en/failed/tiled/bo", flip_enabled() * 100 + flip_state.failed * 10 + target->tiled, target->bo != NULL);
      flip_dbg("  size", res->width0, res->height0);
      return false;
   }

   {
      unsigned i, found = FLIP_SLOTS;

      for (i = 0; i < FLIP_SLOTS; i++)
         if (flip_state.slot[i].owner == res && flip_state.slot[i].spare)
            found = i;
      if (found == FLIP_SLOTS) {
         struct pipe_resource templ = *res;

         for (i = 0; i < FLIP_SLOTS; i++)
            if (!flip_state.slot[i].spare)
               break;
         if (i == FLIP_SLOTS) { /* more buffers than slots: leave it to the copy path */
            flip_dbg("slots full", 0, 0);
            return false;
         }
         templ.reference.count = 0;
         templ.screen = NULL;
         templ.next = NULL;
         templ.bind = (res->bind & ~PIPE_BIND_DISPLAY_TARGET) | PIPE_BIND_LINEAR;
         flip_state.slot[i].spare = screen->resource_create(screen, &templ);
         spare = flip_state.slot[i].spare ? lima_resource(flip_state.slot[i].spare) : NULL;
         if (!spare || spare->tiled || spare->levels[0].stride != target->levels[0].stride) {
            flip_dbg("spare failed", spare != NULL, spare ? spare->tiled : 0);
            pipe_resource_reference(&flip_state.slot[i].spare, NULL);
            flip_state.failed = true;
            return false;
         }
         flip_state.slot[i].owner = res;
         found = i;
      }
      spare = lima_resource(flip_state.slot[found].spare);
   }

   LARGE_INTEGER t0, t1, fq;
   QueryPerformanceCounter(&t0);
   int flip_rc = fullscreen
      ? lima_d3dkmt_flip(lima_d3dkmt_screen_fd(screen), target->bo->handle, target->levels[0].stride, res->width0,
                         res->height0, false)
      : lima_d3dkmt_overlay(lima_d3dkmt_screen_fd(screen), target->bo->handle, target->levels[0].stride, res->width0,
                            res->height0, ox, oy, false);
   QueryPerformanceCounter(&t1);
   QueryPerformanceFrequency(&fq);
   {
      static int m;
      if (m++ < 8)
         flip_dbg("flip call us", (int)((t1.QuadPart - t0.QuadPart) * 1000000 / fq.QuadPart), flip_rc);
   }
   if (flip_rc != 0) {
      flip_dbg("flip call failed", 0, 0);
      flip_state.failed = true;
      return false;
   }
   {
      static int n;
      if (n++ < 3)
         flip_dbg("flip ok", res->width0, res->height0);
   }
   bo = target->bo;
   target->bo = spare->bo;
   spare->bo = bo;
   return true;
}

void
lima_d3dkmt_present(struct pipe_context *ctx, struct pipe_resource *res, void *hdc)
{
   struct pipe_transfer *transfer;
   BITMAPINFO bmi = {0};
   uint8_t *map;

   if (!ctx || !res || !hdc || util_format_get_blocksizebits(res->format) != 32)
      return;

   {
      static int n;
      if (n++ < 2)
         flip_dbg("present called", flip_enabled(), 0);
   }
   {
      LARGE_INTEGER a, b, f;
      bool ok;
      static int k;
      QueryPerformanceCounter(&a);
      ok = present_flip(ctx, res, hdc);
      QueryPerformanceCounter(&b);
      QueryPerformanceFrequency(&f);
      if (k++ < 8)
         flip_dbg("present_flip total us", (int)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart), ok);
      if (ok)
         return;
   }

   {
      static double copy_ms, detile_ms, fast_blit_ms;
      static unsigned fast_frames;

      if (present_fast(ctx, res, hdc, &copy_ms, &detile_ms, &fast_blit_ms)) {
         if (++fast_frames == 20 && present_stats_enabled()) {
            FILE *log = fopen("C:\\Windows\\Temp\\lima_present.txt", "a");

            if (log) {
               fprintf(log, "lima present (fast): sync+copy %.1f ms, detile %.1f ms, BitBlt %.1f ms (%ux%u)\n",
                       copy_ms / fast_frames, detile_ms / fast_frames, fast_blit_ms / fast_frames, res->width0,
                       res->height0);
               fclose(log);
            }
         }
         if (fast_frames >= 20) {
            copy_ms = detile_ms = fast_blit_ms = 0;
            fast_frames = 0;
         }
         return;
      }
   }

   LARGE_INTEGER t0, t1, t2, freq;
   static double map_ms, blit_ms;
   static unsigned frames;

   QueryPerformanceFrequency(&freq);
   QueryPerformanceCounter(&t0);
   map = pipe_texture_map(ctx, res, 0, 0, PIPE_MAP_READ, 0, 0, res->width0, res->height0, &transfer);
   if (!map)
      return;
   QueryPerformanceCounter(&t1);

   bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
   bmi.bmiHeader.biWidth = transfer->stride / 4;
   bmi.bmiHeader.biHeight = -(LONG)res->height0;
   bmi.bmiHeader.biPlanes = 1;
   bmi.bmiHeader.biBitCount = 32;
   bmi.bmiHeader.biCompression = BI_RGB;

   SetDIBitsToDevice((HDC)hdc, 0, 0, res->width0, res->height0, 0, 0, 0, res->height0, map, &bmi, DIB_RGB_COLORS);
   QueryPerformanceCounter(&t2);
   pipe_texture_unmap(ctx, transfer);

   map_ms += (t1.QuadPart - t0.QuadPart) * 1000.0 / freq.QuadPart;
   blit_ms += (t2.QuadPart - t1.QuadPart) * 1000.0 / freq.QuadPart;
   if (++frames == 20 && present_stats_enabled()) {
      char line[160];

      _snprintf(line, sizeof(line), "lima present: map+detile %.1f ms, SetDIBitsToDevice %.1f ms (%ux%u, stride %u)\n",
                map_ms / frames, blit_ms / frames, res->width0, res->height0, transfer->stride);
      {
         FILE *log = fopen("C:\\Windows\\Temp\\lima_present.txt", "a");

         if (log) {
            fputs(line, log);
            fclose(log);
         }
      }
   }
   if (frames >= 20) {
      map_ms = blit_ms = 0;
      frames = 0;
   }
}
