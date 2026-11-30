/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 resources, lock, copy and present on Gallium resources
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <ntstatus.h>
#include <windows.h>
#include <d3dkmthk.h>
#include <d3dumddi.h>

#include "pipe/p_state.h"
#include "util/format/u_format.h"
#include "util/u_inlines.h"
#include "util/u_math.h"
#include "softgpuum_backend.h"
#include "drm-uapi/drm_fourcc.h"
#include "frontend/winsys_handle.h"
#include "pan_resource.h"
#include "panfrost_d3dkmt_public.h"
#include "d3d9_convert.h"
#include "d3d9_device.h"

#define FMT_A8R8G8B8 21
#define FMT_X8R8G8B8 22
#define FMT_D24S8 75
#define FMT_D24X8 77
#define MALI_PITCH_ALIGN 64
#define D3D9_SHARED_VERSION 1

/* Resource-level private data of a shared resource: what OpenResource needs to rebuild the pipe_resource. */
struct d3d9_shared_blob
{
   uint32_t version;
   uint32_t format;
   uint32_t width;
   uint32_t height;
   uint32_t pitch;
   uint32_t flags;
};

static struct d3d9_device *
dev_from(HANDLE h)
{
   return SoftGpuUmGetBackendContext(h);
}

static void
sub_index(const struct d3d9_resource *r, unsigned sub, unsigned *layer, unsigned *level)
{
   *layer = r->layers > 1 ? sub / r->levels : 0;
   *level = r->layers > 1 ? sub % r->levels : sub;
}

static bool
bind_supported(struct d3d9_device *dev, enum pipe_format f, enum pipe_texture_target t, unsigned samples,
               unsigned bind)
{
   return dev->screen->is_format_supported(dev->screen, f, t, samples, samples, bind);
}

static bool
mali_eligible(const struct pipe_resource *t, const D3DDDIARG_CREATERESOURCE *a)
{
   return t->target == PIPE_TEXTURE_2D && t->last_level == 0 && t->array_size == 1 && t->nr_samples <= 1 &&
          a->SurfCount == 1 && !util_format_is_compressed(t->format) &&
          !util_format_is_depth_or_stencil(t->format) && t->usage != PIPE_USAGE_STAGING;
}

static unsigned
mali_stride(struct pipe_resource *res)
{
   return pan_resource(res)->plane.layout.slices[0].tiled_or_linear.row_stride_B;
}

/* The BO is the runtime's allocation, so the miniport can present it without a copy and other processes can open it. */
static struct pipe_resource *
mali_create(struct d3d9_device *dev, const D3DDDIARG_CREATERESOURCE *a, const struct pipe_resource *t, bool shared,
            bool present, uint32_t *alloc)
{
   struct panfrost_d3dkmt_surface surface;
   struct d3d9_shared_blob blob;
   struct pipe_resource lt = *t;
   struct pipe_resource *res;
   unsigned pitch = align(t->width0 * util_format_get_blocksize(t->format), MALI_PITCH_ALIGN);
   bool consumed;

   lt.bind |= PIPE_BIND_LINEAR | (shared ? PIPE_BIND_SHARED : 0);
   memset(&surface, 0, sizeof(surface));
   surface.width = t->width0;
   surface.height = t->height0;
   surface.bits_per_pixel = 32;
   surface.pitch = pitch;
   surface.d3d_format = a->Format;
   surface.primary = a->Flags.Primary;
   surface.vidpn_source_id = a->Flags.Primary ? a->VidPnSourceId : 0;

   if (!panfrost_d3dkmt_runtime_resource_begin(dev->screen, a->hResource, present ? &surface : NULL))
      return NULL;
   if (shared) {
      memset(&blob, 0, sizeof(blob));
      blob.version = D3D9_SHARED_VERSION;
      blob.format = a->Format;
      blob.width = t->width0;
      blob.height = t->height0;
      blob.pitch = pitch;
      blob.flags = a->Flags.Value;
      if (!panfrost_d3dkmt_runtime_resource_set_data(dev->screen, &blob, sizeof(blob))) {
         (void)panfrost_d3dkmt_runtime_resource_end(dev->screen);
         return NULL;
      }
   }
   res = dev->screen->resource_create(dev->screen, &lt);
   consumed = panfrost_d3dkmt_runtime_resource_end(dev->screen);
   if (!res)
      return NULL;
   if (!consumed || mali_stride(res) != pitch) {
      pipe_resource_reference(&res, NULL);
      return NULL;
   }
   *alloc = panfrost_d3dkmt_resource_allocation(dev->screen, res);
   return res;
}

static HRESULT APIENTRY
d3d9_create_resource(HANDLE device, D3DDDIARG_CREATERESOURCE *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *r;
   struct pipe_resource t;
   const D3DDDI_SURFACEINFO *s;
   bool is_buf, cube, volume, mali;
   unsigned i, samples;

   if (!dev || !a || !a->pSurfList || !a->SurfCount)
      return E_INVALIDARG;
   if (a->MultisampleType == D3DDDIMULTISAMPLE_NONMASKABLE ||
       (a->MultisampleType > D3DDDIMULTISAMPLE_NONE && a->MultisampleType < D3DDDIMULTISAMPLE_2_SAMPLES))
      return E_NOTIMPL;
   samples = a->MultisampleType > D3DDDIMULTISAMPLE_NONMASKABLE ? (unsigned)a->MultisampleType : 0;
   s = a->pSurfList;
   is_buf = a->Flags.VertexBuffer || a->Flags.IndexBuffer;
   cube = a->Flags.CubeMap;
   volume = a->Flags.Volume;

   r = calloc(1, sizeof(*r));
   if (!r)
      return E_OUTOFMEMORY;
   r->format = a->Format;
   r->is_buffer = is_buf;
   r->levels = is_buf ? 1 : MAX2(a->MipLevels, 1);
   r->layers = cube ? 6 : 1;

   memset(&t, 0, sizeof(t));
   t.usage = a->Pool == D3DDDIPOOL_SYSTEMMEM || a->Pool == D3DDDIPOOL_STAGINGMEM ? PIPE_USAGE_STAGING :
             a->Flags.Dynamic ? PIPE_USAGE_DYNAMIC : PIPE_USAGE_DEFAULT;
   t.width0 = s[0].Width;
   t.height0 = 1;
   t.depth0 = 1;
   t.array_size = 1;
   if (is_buf) {
      t.target = PIPE_BUFFER;
      t.format = PIPE_FORMAT_R8_UNORM;
      t.bind = a->Flags.VertexBuffer ? PIPE_BIND_VERTEX_BUFFER : PIPE_BIND_INDEX_BUFFER;
   } else {
      t.format = d3d9_convert_format(a->Format);
      if (t.format == PIPE_FORMAT_NONE) {
         free(r);
         return E_NOTIMPL;
      }
      t.height0 = s[0].Height;
      t.last_level = r->levels - 1;
      t.nr_samples = samples;
      if (samples && (cube || volume || r->levels > 1 || !(a->Flags.RenderTarget || a->Flags.ZBuffer) ||
                      !bind_supported(dev, t.format, PIPE_TEXTURE_2D, samples,
                                      a->Flags.ZBuffer ? PIPE_BIND_DEPTH_STENCIL : PIPE_BIND_RENDER_TARGET))) {
         free(r);
         return E_NOTIMPL;
      }
      t.target = cube ? PIPE_TEXTURE_CUBE : volume ? PIPE_TEXTURE_3D : PIPE_TEXTURE_2D;
      if (volume)
         t.depth0 = s[0].Depth;
      if (cube)
         t.array_size = 6;
      if (t.usage != PIPE_USAGE_STAGING) {
         if (a->Flags.ZBuffer)
            t.bind |= PIPE_BIND_DEPTH_STENCIL;
         if (a->Flags.RenderTarget || a->Flags.Primary)
            t.bind |= PIPE_BIND_RENDER_TARGET;
         if (!samples && (a->Flags.Texture || a->Flags.RenderTarget || a->Flags.ZBuffer)) {
            if (bind_supported(dev, t.format, t.target, 0, PIPE_BIND_SAMPLER_VIEW))
               t.bind |= PIPE_BIND_SAMPLER_VIEW;
         }
         if (a->Flags.Texture && r->levels > 1 &&
             bind_supported(dev, t.format, t.target, 0, PIPE_BIND_RENDER_TARGET))
            t.bind |= PIPE_BIND_RENDER_TARGET;
      }
   }
   mali = !is_buf && mali_eligible(&t, a) &&
          (a->Flags.SharedResource || a->Flags.Primary || (a->Flags.RenderTarget && !samples &&
                                                         (a->Format == FMT_A8R8G8B8 || a->Format == FMT_X8R8G8B8)));
   if (a->Flags.SharedResource && !mali) {
      free(r);
      return E_NOTIMPL;
   }
   if (mali) {
      bool present = a->Flags.Primary || a->Flags.RenderTarget;

      present = present && (a->Format == FMT_A8R8G8B8 || a->Format == FMT_X8R8G8B8);
      r->res = mali_create(dev, a, &t, a->Flags.SharedResource, present, &r->alloc);
      r->present = present;
   } else {
      r->res = dev->screen->resource_create(dev->screen, &t);
   }
   if (!r->res) {
      free(r);
      return E_OUTOFMEMORY;
   }
   r->xfer = calloc(r->levels * r->layers, sizeof(*r->xfer));
   if (!r->xfer) {
      pipe_resource_reference(&r->res, NULL);
      free(r);
      return E_OUTOFMEMORY;
   }

   for (i = 0; i < a->SurfCount && i < r->levels * r->layers; i++) {
      unsigned layer, level;
      struct pipe_box box;

      if (!s[i].pSysMem)
         continue;
      if (is_buf) {
         dev->pipe->buffer_subdata(dev->pipe, r->res, PIPE_MAP_WRITE, 0, s[i].Width, s[i].pSysMem);
         continue;
      }
      sub_index(r, i, &layer, &level);
      u_box_3d(0, 0, cube ? layer : 0, u_minify(t.width0, level), u_minify(t.height0, level),
               volume ? u_minify(t.depth0, level) : 1, &box);
      dev->pipe->texture_subdata(dev->pipe, r->res, level, PIPE_MAP_WRITE, &box,
                                 s[i].pSysMem, s[i].SysMemPitch, s[i].SysMemSlicePitch);
   }

   if (!mali && !is_buf && !samples && !a->Flags.ZBuffer && (a->Flags.RenderTarget || a->Flags.Primary) &&
       (a->Format == FMT_A8R8G8B8 || a->Format == FMT_X8R8G8B8) && dev->orig.pfnCreateResource) {
      D3DDDIARG_CREATERESOURCE copy = *a;

      if (SUCCEEDED(dev->orig.pfnCreateResource(device, &copy)))
         r->sg = copy.hResource;
   }
   a->hResource = r;
   return S_OK;
}

static void
unbind_resource(struct d3d9_device *dev, struct d3d9_resource *r)
{
   unsigned i;

   for (i = 0; i < D3D9_MAX_SAMPLERS; i++) {
      if (dev->textures[i] == r) {
         dev->textures[i] = NULL;
         pipe_sampler_view_reference(&dev->views[i], NULL);
         dev->sampler_dirty = true;
      }
   }
   for (i = 0; i < D3D9_MAX_STREAMS; i++) {
      if (dev->stream[i].res == r) {
         dev->stream[i].res = NULL;
         dev->velems_dirty = true;
      }
   }
   if (dev->index.res == r)
      dev->index.res = NULL;
   if (dev->rt == r)
      dev->rt = NULL;
   if (dev->zs == r)
      dev->zs = NULL;
}

static HRESULT APIENTRY
d3d9_destroy_resource(HANDLE device, HANDLE handle)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *r = handle;
   unsigned i;

   if (!dev || !r)
      return E_INVALIDARG;
   unbind_resource(dev, r);
   for (i = 0; i < r->levels * r->layers; i++) {
      if (!r->xfer[i])
         continue;
      if (r->is_buffer)
         dev->pipe->buffer_unmap(dev->pipe, r->xfer[i]);
      else
         dev->pipe->texture_unmap(dev->pipe, r->xfer[i]);
   }
   if (r->sg && dev->orig.pfnDestroyResource)
      dev->orig.pfnDestroyResource(device, r->sg);
   pipe_resource_reference(&r->res, NULL);
   free(r->xfer);
   free(r);
   return S_OK;
}

static HRESULT APIENTRY
d3d9_lock(HANDLE device, D3DDDIARG_LOCK *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *r;
   struct pipe_box box;
   unsigned usage = 0, layer, level, w, h;
   void *ptr;

   if (!dev || !a || !a->hResource)
      return E_INVALIDARG;
   r = a->hResource;
   if (a->SubResourceIndex >= r->levels * r->layers)
      return E_INVALIDARG;
   if (r->xfer[a->SubResourceIndex] || r->res->nr_samples > 1)
      return E_FAIL;
   if (a->Flags.NotifyOnly)
      return S_OK;

   if (a->Flags.ReadOnly)
      usage = PIPE_MAP_READ;
   else if (a->Flags.WriteOnly)
      usage = PIPE_MAP_WRITE;
   else
      usage = PIPE_MAP_READ_WRITE;
   if (a->Flags.Discard)
      usage |= PIPE_MAP_WRITE | PIPE_MAP_DISCARD_WHOLE_RESOURCE;
   if (a->Flags.NoOverwrite)
      usage |= PIPE_MAP_UNSYNCHRONIZED;
   if (a->Flags.DoNotWait)
      usage |= PIPE_MAP_DONTBLOCK;

   sub_index(r, a->SubResourceIndex, &layer, &level);
   if (r->is_buffer) {
      unsigned off = a->Flags.RangeValid ? a->Range.Offset : 0;
      unsigned size = a->Flags.RangeValid ? a->Range.Size : r->res->width0;

      u_box_1d(off, size, &box);
      ptr = dev->pipe->buffer_map(dev->pipe, r->res, 0, usage, &box, &r->xfer[a->SubResourceIndex]);
   } else {
      w = u_minify(r->res->width0, level);
      h = u_minify(r->res->height0, level);
      u_box_3d(0, 0, r->layers > 1 ? layer : 0, w, h,
               r->res->target == PIPE_TEXTURE_3D ? u_minify(r->res->depth0, level) : 1, &box);
      if (a->Flags.AreaValid) {
         if (a->Area.right <= a->Area.left || a->Area.bottom <= a->Area.top)
            return E_INVALIDARG;
         box.x = a->Area.left;
         box.y = a->Area.top;
         box.width = a->Area.right - a->Area.left;
         box.height = a->Area.bottom - a->Area.top;
      }
      if (a->Flags.BoxValid && r->res->target == PIPE_TEXTURE_3D) {
         if (a->Box.Right <= a->Box.Left || a->Box.Bottom <= a->Box.Top || a->Box.Back <= a->Box.Front)
            return E_INVALIDARG;
         box.x = a->Box.Left;
         box.y = a->Box.Top;
         box.z = a->Box.Front;
         box.width = a->Box.Right - a->Box.Left;
         box.height = a->Box.Bottom - a->Box.Top;
         box.depth = a->Box.Back - a->Box.Front;
      }
      ptr = dev->pipe->texture_map(dev->pipe, r->res, level, usage, &box, &r->xfer[a->SubResourceIndex]);
   }
   if (!ptr) {
      r->xfer[a->SubResourceIndex] = NULL;
      return a->Flags.DoNotWait ? ((HRESULT)0x8876021CL) : E_FAIL;
   }
   a->pSurfData = ptr;
   a->Pitch = r->xfer[a->SubResourceIndex]->stride;
   a->SlicePitch = (UINT)r->xfer[a->SubResourceIndex]->layer_stride;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_unlock(HANDLE device, CONST D3DDDIARG_UNLOCK *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *r;

   if (!dev || !a || !a->hResource)
      return E_INVALIDARG;
   r = a->hResource;
   if (a->SubResourceIndex >= r->levels * r->layers)
      return E_INVALIDARG;
   if (!r->xfer[a->SubResourceIndex])
      return S_OK;
   if (r->is_buffer)
      dev->pipe->buffer_unmap(dev->pipe, r->xfer[a->SubResourceIndex]);
   else
      dev->pipe->texture_unmap(dev->pipe, r->xfer[a->SubResourceIndex]);
   r->xfer[a->SubResourceIndex] = NULL;
   return S_OK;
}

static void
rect_box(const RECT *rc, unsigned layer, struct pipe_box *box)
{
   u_box_3d(rc->left, rc->top, layer, rc->right - rc->left, rc->bottom - rc->top, 1, box);
}

static HRESULT APIENTRY
d3d9_blt(HANDLE device, CONST D3DDDIARG_BLT *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *src, *dst;
   struct pipe_blit_info b;
   unsigned sl, slevel, dl, dlevel;

   if (!dev || !a || !a->hSrcResource || !a->hDstResource)
      return E_INVALIDARG;
   src = a->hSrcResource;
   dst = a->hDstResource;
   sub_index(src, a->SrcSubResourceIndex, &sl, &slevel);
   sub_index(dst, a->DstSubResourceIndex, &dl, &dlevel);

   memset(&b, 0, sizeof(b));
   b.src.resource = src->res;
   b.src.level = slevel;
   b.src.format = src->res->format;
   rect_box(&a->SrcRect, sl, &b.src.box);
   b.dst.resource = dst->res;
   b.dst.level = dlevel;
   b.dst.format = dst->res->format;
   rect_box(&a->DstRect, dl, &b.dst.box);
   if (a->Flags.MirrorLeftRight) {
      b.src.box.x += b.src.box.width;
      b.src.box.width = -b.src.box.width;
   }
   if (a->Flags.MirrorUpDown) {
      b.src.box.y += b.src.box.height;
      b.src.box.height = -b.src.box.height;
   }
   b.mask = util_format_get_mask(dst->res->format);
   b.filter = a->Flags.Linear ? PIPE_TEX_FILTER_LINEAR : PIPE_TEX_FILTER_NEAREST;
   dev->pipe->blit(dev->pipe, &b);
   return S_OK;
}

static HRESULT APIENTRY
d3d9_color_fill(HANDLE device, CONST D3DDDIARG_COLORFILL *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *r;
   struct pipe_surface surf;
   union pipe_color_union c;
   unsigned layer, level;

   if (!dev || !a || !a->hResource)
      return E_INVALIDARG;
   r = a->hResource;
   sub_index(r, a->SubResourceIndex, &layer, &level);
   memset(&surf, 0, sizeof(surf));
   surf.texture = r->res;
   surf.format = r->res->format;
   surf.nr_samples = r->res->nr_samples > 1 ? r->res->nr_samples : 0;
   surf.level = level;
   surf.first_layer = surf.last_layer = layer;
   c.f[0] = ((a->Color >> 16) & 0xff) / 255.0f;
   c.f[1] = ((a->Color >> 8) & 0xff) / 255.0f;
   c.f[2] = (a->Color & 0xff) / 255.0f;
   c.f[3] = ((a->Color >> 24) & 0xff) / 255.0f;
   dev->pipe->clear_render_target(dev->pipe, &surf, &c, a->DstRect.left, a->DstRect.top,
                                  a->DstRect.right - a->DstRect.left,
                                  a->DstRect.bottom - a->DstRect.top, false);
   return S_OK;
}

static HRESULT APIENTRY
d3d9_depth_fill(HANDLE device, CONST D3DDDIARG_DEPTHFILL *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *r;
   struct pipe_surface surf;
   unsigned flags = PIPE_CLEAR_DEPTH, stencil = 0;
   double depth;
   float f;

   if (!dev || !a || !a->hResource)
      return E_INVALIDARG;
   r = a->hResource;
   switch (r->format) {
   case FMT_D24S8:
      depth = (a->Depth >> 8) / 16777215.0;
      stencil = a->Depth & 0xff;
      flags |= PIPE_CLEAR_STENCIL;
      break;
   case FMT_D24X8:
      depth = (a->Depth >> 8) / 16777215.0;
      break;
   case 80:
   case 70:
      depth = (a->Depth & 0xffff) / 65535.0;
      break;
   default:
      memcpy(&f, &a->Depth, sizeof(f));
      depth = f;
      break;
   }
   memset(&surf, 0, sizeof(surf));
   surf.texture = r->res;
   surf.format = r->res->format;
   surf.nr_samples = r->res->nr_samples > 1 ? r->res->nr_samples : 0;
   dev->pipe->clear_depth_stencil(dev->pipe, &surf, flags, depth, stencil, a->DstRect.left,
                                  a->DstRect.top, a->DstRect.right - a->DstRect.left,
                                  a->DstRect.bottom - a->DstRect.top, false);
   return S_OK;
}

static HRESULT APIENTRY
d3d9_generate_mips(HANDLE device, CONST D3DDDIARG_GENERATEMIPSUBLEVELS *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *r;
   unsigned level, layer;

   if (!dev || !a || !a->hResource)
      return E_INVALIDARG;
   r = a->hResource;
   for (layer = 0; layer < r->layers; layer++) {
      for (level = 1; level < r->levels; level++) {
         struct pipe_blit_info b;

         memset(&b, 0, sizeof(b));
         b.src.resource = b.dst.resource = r->res;
         b.src.format = b.dst.format = r->res->format;
         b.src.level = level - 1;
         b.dst.level = level;
         u_box_3d(0, 0, layer, u_minify(r->res->width0, level - 1),
                  u_minify(r->res->height0, level - 1), 1, &b.src.box);
         u_box_3d(0, 0, layer, u_minify(r->res->width0, level),
                  u_minify(r->res->height0, level), 1, &b.dst.box);
         b.mask = util_format_get_mask(r->res->format);
         b.filter = PIPE_TEX_FILTER_LINEAR;
         dev->pipe->blit(dev->pipe, &b);
      }
   }
   return S_OK;
}

static HRESULT APIENTRY
d3d9_buf_blt(HANDLE device, CONST D3DDDIARG_BUFFERBLT *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *src, *dst;
   struct pipe_box box;

   if (!dev || !a || !a->hSrcResource || !a->hDstResource)
      return E_INVALIDARG;
   src = a->hSrcResource;
   dst = a->hDstResource;
   u_box_1d(a->SrcRange.Offset, a->SrcRange.Size, &box);
   dev->pipe->resource_copy_region(dev->pipe, dst->res, 0, a->Offset, 0, 0, src->res, 0, &box);
   return S_OK;
}

static HRESULT APIENTRY
d3d9_tex_blt(HANDLE device, CONST D3DDDIARG_TEXBLT *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *src, *dst;
   unsigned level;

   if (!dev || !a || !a->hSrcResource || !a->hDstResource)
      return E_INVALIDARG;
   src = a->hSrcResource;
   dst = a->hDstResource;
   for (level = 0; level < MIN2(src->levels, dst->levels); level++) {
      struct pipe_box box;

      u_box_3d(0, 0, src->layers > 1 ? a->CubeMapFace : 0, u_minify(src->res->width0, level),
               u_minify(src->res->height0, level),
               src->res->target == PIPE_TEXTURE_3D ? u_minify(src->res->depth0, level) : 1, &box);
      dev->pipe->resource_copy_region(dev->pipe, dst->res, level,
                                      level ? 0 : a->DstPoint.x, level ? 0 : a->DstPoint.y,
                                      dst->layers > 1 ? a->CubeMapFace : 0, src->res, level, &box);
   }
   return S_OK;
}

static HRESULT
present_zero_copy(struct d3d9_device *dev, CONST D3DDDIARG_PRESENT *a, const struct d3d9_resource *src,
                  const struct d3d9_resource *dst)
{
   D3DDDICB_PRESENT present;

   if (a->Flags.ColorFill || a->FlipInterval != D3DDDI_FLIPINTERVAL_IMMEDIATE || !dev->callbacks ||
       !dev->callbacks->pfnPresentCb)
      return E_NOTIMPL;
   if (a->Flags.Flip ? (a->Flags.Blt || dst) : !dst)
      return E_INVALIDARG;
   if (!a->Flags.Flip && (!dst->present || !dst->alloc))
      return E_NOTIMPL;

   dev->pipe->flush(dev->pipe, NULL, 0);
   memset(&present, 0, sizeof(present));
   present.hSrcAllocation = src->alloc;
   present.hDstAllocation = dst ? dst->alloc : 0;
   present.hContext = panfrost_d3dkmt_present_context(dev->screen);
   if (!present.hContext)
      return E_FAIL;
   return dev->callbacks->pfnPresentCb(dev->rt_device, &present);
}

static HRESULT APIENTRY
d3d9_present(HANDLE device, CONST D3DDDIARG_PRESENT *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *src, *dst;
   D3DDDIARG_PRESENT copy;
   SOFTGPUUM_RESOURCE_MAPPING m;
   struct pipe_transfer *xfer;
   struct pipe_box box;
   const uint8_t *in;
   unsigned level, layer, y, rows, bytes;

   if (!dev || !a || !a->hSrcResource)
      return E_INVALIDARG;
   src = a->hSrcResource;
   dst = a->hDstResource;
   if (src->present && src->alloc)
      return present_zero_copy(dev, a, src, dst);
   if (!dev->orig.pfnPresent)
      return E_INVALIDARG;
   if (!src->sg)
      return E_NOTIMPL;

   sub_index(src, a->SrcSubResourceIndex, &layer, &level);
   dev->pipe->flush(dev->pipe, NULL, 0);
   u_box_2d(0, 0, u_minify(src->res->width0, level), u_minify(src->res->height0, level), &box);
   in = dev->pipe->texture_map(dev->pipe, src->res, level, PIPE_MAP_READ, &box, &xfer);
   if (!in)
      return E_FAIL;
   if (SUCCEEDED(SoftGpuUmMapResource(device, src->sg, 0, TRUE, &m))) {
      bytes = MIN2(box.width * 4u, m.Pitch);
      rows = MIN2((unsigned)box.height, m.Height);
      for (y = 0; y < rows; y++)
         memcpy((uint8_t *)m.Data + (size_t)y * m.Pitch, in + (size_t)y * xfer->stride, bytes);
      SoftGpuUmUnmapResource(device, &m);
   }
   dev->pipe->texture_unmap(dev->pipe, xfer);

   copy = *a;
   copy.hSrcResource = src->sg;
   copy.hDstResource = dst ? dst->sg : NULL;
   return dev->orig.pfnPresent(device, &copy);
}

static HRESULT APIENTRY
d3d9_open_resource(HANDLE device, D3DDDIARG_OPENRESOURCE *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *r;
   struct d3d9_shared_blob blob;
   struct pipe_resource t, *res;
   struct winsys_handle whandle;
   const void *data;
   uint32_t data_size, bo_size;
   bool consumed;

   if (!dev || !a || a->NumAllocations != 1 || !a->pOpenAllocationInfo || !a->pOpenAllocationInfo[0].hAllocation ||
       !a->hResource)
      return E_INVALIDARG;
   if (!panfrost_d3dkmt_parse_resource_private(a->pPrivateDriverData, a->PrivateDriverDataSize, &bo_size, &data,
                                               &data_size) ||
       data_size != sizeof(blob))
      return E_INVALIDARG;
   memcpy(&blob, data, sizeof(blob));
   if (blob.version != D3D9_SHARED_VERSION || !blob.width || !blob.height || !blob.pitch)
      return E_INVALIDARG;

   memset(&t, 0, sizeof(t));
   t.target = PIPE_TEXTURE_2D;
   t.format = d3d9_convert_format(blob.format);
   if (t.format == PIPE_FORMAT_NONE)
      return E_NOTIMPL;
   t.width0 = blob.width;
   t.height0 = blob.height;
   t.depth0 = t.array_size = 1;
   t.usage = PIPE_USAGE_DEFAULT;
   t.bind = PIPE_BIND_LINEAR | PIPE_BIND_SHARED;
   if (blob.flags & 1u)
      t.bind |= PIPE_BIND_RENDER_TARGET;
   if (bind_supported(dev, t.format, t.target, 0, PIPE_BIND_SAMPLER_VIEW))
      t.bind |= PIPE_BIND_SAMPLER_VIEW;
   if (!mali_eligible(&t, &(D3DDDIARG_CREATERESOURCE){ .SurfCount = 1 }))
      return E_NOTIMPL;

   r = calloc(1, sizeof(*r));
   if (!r)
      return E_OUTOFMEMORY;
   r->xfer = calloc(1, sizeof(*r->xfer));
   if (!r->xfer) {
      free(r);
      return E_OUTOFMEMORY;
   }
   memset(&whandle, 0, sizeof(whandle));
   whandle.type = WINSYS_HANDLE_TYPE_FD;
   whandle.handle = (HANDLE)(uintptr_t)1; /* The runtime-mode kmod ignores the value and adopts the opened allocation. */
   whandle.modifier = DRM_FORMAT_MOD_LINEAR;
   whandle.stride = blob.pitch;

   if (!panfrost_d3dkmt_open_runtime_resource_begin(dev->screen, a->hResource, a->pOpenAllocationInfo[0].hAllocation,
                                                    bo_size)) {
      free(r->xfer);
      free(r);
      return E_FAIL;
   }
   res = dev->screen->resource_from_handle(dev->screen, &t, &whandle, PIPE_HANDLE_USAGE_FRAMEBUFFER_WRITE);
   consumed = panfrost_d3dkmt_runtime_resource_end(dev->screen);
   if (res && (!consumed || mali_stride(res) != blob.pitch))
      pipe_resource_reference(&res, NULL);
   if (!res) {
      free(r->xfer);
      free(r);
      return E_FAIL;
   }
   r->res = res;
   r->format = blob.format;
   r->levels = r->layers = 1;
   r->alloc = a->pOpenAllocationInfo[0].hAllocation;
   r->present = (blob.flags & 1u) && (blob.format == FMT_A8R8G8B8 || blob.format == FMT_X8R8G8B8) &&
                (blob.flags & 0x8000u);
   a->hResource = r;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_flush(HANDLE device)
{
   struct d3d9_device *dev = dev_from(device);

   if (!dev)
      return E_INVALIDARG;
   dev->pipe->flush(dev->pipe, NULL, 0);
   return dev->orig.pfnFlush ? dev->orig.pfnFlush(device) : S_OK;
}

void
d3d9_resource_install(D3DDDI_DEVICEFUNCS *f)
{
   f->pfnCreateResource = d3d9_create_resource;
   f->pfnDestroyResource = d3d9_destroy_resource;
   f->pfnLock = d3d9_lock;
   f->pfnUnlock = d3d9_unlock;
   f->pfnBlt = d3d9_blt;
   f->pfnColorFill = d3d9_color_fill;
   f->pfnDepthFill = d3d9_depth_fill;
   f->pfnGenerateMipSubLevels = d3d9_generate_mips;
   f->pfnBufBlt = d3d9_buf_blt;
   f->pfnTexBlt = d3d9_tex_blt;
   f->pfnPresent = d3d9_present;
   f->pfnOpenResource = d3d9_open_resource;
   f->pfnFlush = d3d9_flush;
}
