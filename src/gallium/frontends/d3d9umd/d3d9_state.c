/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 render, sampler, stream and framebuffer state mapped to Gallium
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
#include "util/u_inlines.h"
#include "util/u_math.h"
#include "util/u_sampler.h"
#include "softgpuum_backend.h"
#include "d3d9_convert.h"
#include "d3d9_device.h"
#include "d3d9_shaders.h"

enum {
   RS_ZENABLE = 7, RS_FILLMODE = 8, RS_ZWRITEENABLE = 14, RS_ALPHATESTENABLE = 15,
   RS_SRCBLEND = 19, RS_DESTBLEND = 20, RS_CULLMODE = 22, RS_ZFUNC = 23,
   RS_ALPHAREF = 24, RS_ALPHAFUNC = 25, RS_ALPHABLENDENABLE = 27,
   RS_STENCILENABLE = 52, RS_STENCILFAIL = 53, RS_STENCILZFAIL = 54,
   RS_STENCILPASS = 55, RS_STENCILFUNC = 56, RS_STENCILREF = 57,
   RS_STENCILMASK = 58, RS_STENCILWRITEMASK = 59,
   RS_CLIPPLANEENABLE = 152, RS_MULTISAMPLEANTIALIAS = 161, RS_MULTISAMPLEMASK = 162, RS_COLORWRITEENABLE = 168, RS_BLENDOP = 171, RS_SCISSORTESTENABLE = 174,
   RS_SLOPESCALEDEPTHBIAS = 175, RS_TWOSIDEDSTENCILMODE = 185,
   RS_CCW_STENCILFAIL = 186, RS_CCW_STENCILZFAIL = 187, RS_CCW_STENCILPASS = 188,
   RS_CCW_STENCILFUNC = 189, RS_BLENDFACTOR = 193, RS_DEPTHBIAS = 195,
   RS_SEPARATEALPHABLENDENABLE = 206, RS_SRCBLENDALPHA = 207,
   RS_DESTBLENDALPHA = 208, RS_BLENDOPALPHA = 209,
};

enum {
   TSS_ADDRESSU = 13, TSS_ADDRESSV = 14, TSS_BORDERCOLOR = 15, TSS_MAGFILTER = 16,
   TSS_MINFILTER = 17, TSS_MIPFILTER = 18, TSS_MIPMAPLODBIAS = 19,
   TSS_MAXMIPLEVEL = 20, TSS_MAXANISOTROPY = 21, TSS_ADDRESSW = 25,
};

static float
as_float(uint32_t v)
{
   float f;

   memcpy(&f, &v, sizeof(f));
   return f;
}

static struct d3d9_device *
dev_from(HANDLE h)
{
   return SoftGpuUmGetBackendContext(h);
}

static void
set_defaults(struct d3d9_device *dev)
{
   unsigned i;

   memset(dev->rs, 0, sizeof(dev->rs));
   dev->rs[RS_ZENABLE] = 1;
   dev->rs[RS_FILLMODE] = 3;
   dev->rs[RS_ZWRITEENABLE] = 1;
   dev->rs[RS_SRCBLEND] = 2;
   dev->rs[RS_DESTBLEND] = 1;
   dev->rs[RS_CULLMODE] = 3;
   dev->rs[RS_ZFUNC] = 4;
   dev->rs[RS_ALPHAFUNC] = 8;
   dev->rs[RS_STENCILFAIL] = 1;
   dev->rs[RS_STENCILZFAIL] = 1;
   dev->rs[RS_STENCILPASS] = 1;
   dev->rs[RS_STENCILFUNC] = 8;
   dev->rs[RS_STENCILMASK] = 0xffffffffu;
   dev->rs[RS_STENCILWRITEMASK] = 0xffffffffu;
   dev->rs[RS_CCW_STENCILFAIL] = 1;
   dev->rs[RS_CCW_STENCILZFAIL] = 1;
   dev->rs[RS_CCW_STENCILPASS] = 1;
   dev->rs[RS_CCW_STENCILFUNC] = 8;
   dev->rs[RS_COLORWRITEENABLE] = 0xf;
   dev->rs[RS_MULTISAMPLEANTIALIAS] = 1;
   dev->rs[RS_MULTISAMPLEMASK] = 0xffffffffu;
   dev->rs[RS_BLENDOP] = 1;
   dev->rs[RS_BLENDOPALPHA] = 1;
   dev->rs[RS_SRCBLENDALPHA] = 2;
   dev->rs[RS_DESTBLENDALPHA] = 1;
   dev->rs[RS_BLENDFACTOR] = 0xffffffffu;

   for (i = 0; i < D3D9_MAX_SAMPLERS; i++) {
      dev->tss[i][TSS_ADDRESSU] = 1;
      dev->tss[i][TSS_ADDRESSV] = 1;
      dev->tss[i][TSS_ADDRESSW] = 1;
      dev->tss[i][TSS_MAGFILTER] = 1;
      dev->tss[i][TSS_MINFILTER] = 1;
      dev->tss[i][TSS_MIPFILTER] = 0;
      dev->tss[i][TSS_MAXANISOTROPY] = 1;
   }
   dev->z_max = 1.0f;
   dev->blend_dirty = dev->dsa_dirty = dev->rast_dirty = true;
   dev->sampler_dirty = dev->vp_dirty = dev->fb_dirty = dev->velems_dirty = true;
}

void
d3d9_state_init(struct d3d9_device *dev)
{
   set_defaults(dev);
}

void
d3d9_state_fini(struct d3d9_device *dev)
{
   struct pipe_context *pipe = dev->pipe;
   unsigned i;

   pipe->bind_blend_state(pipe, NULL);
   pipe->bind_depth_stencil_alpha_state(pipe, NULL);
   pipe->bind_rasterizer_state(pipe, NULL);
   if (dev->blend_cso)
      pipe->delete_blend_state(pipe, dev->blend_cso);
   if (dev->dsa_cso)
      pipe->delete_depth_stencil_alpha_state(pipe, dev->dsa_cso);
   if (dev->rast_cso)
      pipe->delete_rasterizer_state(pipe, dev->rast_cso);
   if (dev->velems_cso)
      pipe->delete_vertex_elements_state(pipe, dev->velems_cso);
   for (i = 0; i < D3D9_MAX_SAMPLERS; i++) {
      if (dev->sampler_cso[i])
         pipe->delete_sampler_state(pipe, dev->sampler_cso[i]);
      pipe_sampler_view_reference(&dev->views[i], NULL);
   }
   for (i = 0; i < PIPE_MAX_COLOR_BUFS; i++)
      pipe_resource_reference(&dev->fb.cbufs[i].texture, NULL);
   pipe_resource_reference(&dev->fb.zsbuf.texture, NULL);
}

static HRESULT APIENTRY
d3d9_set_render_state(HANDLE device, CONST D3DDDIARG_RENDERSTATE *a)
{
   struct d3d9_device *dev = dev_from(device);

   if (!dev || !a || (unsigned)a->State >= D3D9_RS_COUNT)
      return E_INVALIDARG;
   dev->rs[a->State] = a->Value;
   switch (a->State) {
   case RS_ALPHABLENDENABLE: case RS_SRCBLEND: case RS_DESTBLEND: case RS_BLENDOP:
   case RS_COLORWRITEENABLE: case RS_SEPARATEALPHABLENDENABLE: case RS_SRCBLENDALPHA:
   case RS_DESTBLENDALPHA: case RS_BLENDOPALPHA:
      dev->blend_dirty = true;
      break;
   case RS_ZENABLE: case RS_ZWRITEENABLE: case RS_ZFUNC: case RS_ALPHATESTENABLE:
   case RS_ALPHAREF: case RS_ALPHAFUNC: case RS_STENCILENABLE: case RS_STENCILFAIL:
   case RS_STENCILZFAIL: case RS_STENCILPASS: case RS_STENCILFUNC:
   case RS_STENCILMASK: case RS_STENCILWRITEMASK: case RS_TWOSIDEDSTENCILMODE:
   case RS_CCW_STENCILFAIL: case RS_CCW_STENCILZFAIL: case RS_CCW_STENCILPASS:
   case RS_CCW_STENCILFUNC:
      dev->dsa_dirty = true;
      break;
   case RS_FILLMODE: case RS_CULLMODE: case RS_SCISSORTESTENABLE:
   case RS_SLOPESCALEDEPTHBIAS: case RS_DEPTHBIAS: case RS_MULTISAMPLEANTIALIAS:
   case RS_MULTISAMPLEMASK:
      dev->rast_dirty = true;
      break;
   default:
      break;
   }
   return S_OK;
}

static unsigned
sampler_slot(unsigned stage)
{
   if (stage < D3D9_PS_SAMPLERS)
      return stage;
   if (stage >= D3D9_VS_SAMPLER_STAGE0 && stage < D3D9_VS_SAMPLER_STAGE0 + D3D9_VS_SAMPLERS)
      return D3D9_PS_SAMPLERS + stage - D3D9_VS_SAMPLER_STAGE0;
   return D3D9_MAX_SAMPLERS;
}

static HRESULT APIENTRY
d3d9_set_texture_stage_state(HANDLE device, CONST D3DDDIARG_TEXTURESTAGESTATE *a)
{
   struct d3d9_device *dev = dev_from(device);

   if (!dev || !a)
      return E_INVALIDARG;
   unsigned stage = sampler_slot(a->Stage);

   if (stage >= D3D9_MAX_SAMPLERS || (unsigned)a->State >= D3D9_TSS_COUNT)
      return S_OK;
   dev->tss[stage][a->State] = a->Value;
   dev->sampler_dirty = true;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_texture(HANDLE device, UINT stage, HANDLE handle)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *r = handle;
   struct pipe_sampler_view tmpl;

   if (!dev)
      return E_INVALIDARG;
   stage = sampler_slot(stage);
   if (stage >= D3D9_MAX_SAMPLERS)
      return S_OK;
   dev->textures[stage] = r;
   pipe_sampler_view_reference(&dev->views[stage], NULL);
   if (r && r->res) {
      u_sampler_view_default_template(&tmpl, r->res, r->res->format);
      dev->views[stage] = dev->pipe->create_sampler_view(dev->pipe, r->res, &tmpl);
   }
   dev->sampler_dirty = true;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_viewport(HANDLE device, CONST D3DDDIARG_VIEWPORTINFO *a)
{
   struct d3d9_device *dev = dev_from(device);

   if (!dev || !a)
      return E_INVALIDARG;
   dev->vp_x = a->X;
   dev->vp_y = a->Y;
   dev->vp_w = a->Width;
   dev->vp_h = a->Height;
   dev->vp_dirty = true;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_zrange(HANDLE device, CONST D3DDDIARG_ZRANGE *a)
{
   struct d3d9_device *dev = dev_from(device);

   if (!dev || !a)
      return E_INVALIDARG;
   dev->z_min = a->MinZ;
   dev->z_max = a->MaxZ;
   dev->vp_dirty = true;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_scissor_rect(HANDLE device, CONST RECT *r)
{
   struct d3d9_device *dev = dev_from(device);

   if (!dev || !r)
      return E_INVALIDARG;
   dev->scissor.minx = MAX2(r->left, 0);
   dev->scissor.miny = MAX2(r->top, 0);
   dev->scissor.maxx = MAX2(r->right, 0);
   dev->scissor.maxy = MAX2(r->bottom, 0);
   dev->rast_dirty = true;
   return S_OK;
}

static void
update_fb_size(struct d3d9_device *dev)
{
   struct pipe_resource *t = dev->fb.cbufs[0].texture ? dev->fb.cbufs[0].texture
                                                      : dev->fb.zsbuf.texture;
   unsigned level = dev->fb.cbufs[0].texture ? dev->fb.cbufs[0].level
                                             : dev->fb.zsbuf.level;

   dev->fb.width = t ? u_minify(t->width0, level) : 0;
   dev->fb.height = t ? u_minify(t->height0, level) : 0;
   dev->fb.samples = t ? MAX2(t->nr_samples, 1) : 0;
   dev->rast_dirty = true;
}

static HRESULT APIENTRY
d3d9_set_render_target(HANDLE device, CONST D3DDDIARG_SETRENDERTARGET *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *r;
   unsigned i;

   if (!dev || !a || a->RenderTargetIndex >= PIPE_MAX_COLOR_BUFS)
      return E_INVALIDARG;
   r = a->hRenderTarget;
   i = a->RenderTargetIndex;
   pipe_resource_reference(&dev->fb.cbufs[i].texture, r ? r->res : NULL);
   if (r && r->res) {
      dev->fb.cbufs[i].format = r->res->format;
      dev->fb.cbufs[i].nr_samples = r->res->nr_samples > 1 ? r->res->nr_samples : 0;
      dev->fb.cbufs[i].level = a->SubResourceIndex;
      dev->fb.cbufs[i].first_layer = dev->fb.cbufs[i].last_layer = 0;
   }
   dev->fb.nr_cbufs = 0;
   for (i = 0; i < PIPE_MAX_COLOR_BUFS; i++)
      if (dev->fb.cbufs[i].texture)
         dev->fb.nr_cbufs = i + 1;
   if (a->RenderTargetIndex == 0)
      dev->rt = r;
   update_fb_size(dev);
   dev->fb_dirty = true;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_depth_stencil(HANDLE device, CONST D3DDDIARG_SETDEPTHSTENCIL *a)
{
   struct d3d9_device *dev = dev_from(device);
   struct d3d9_resource *r;

   if (!dev || !a)
      return E_INVALIDARG;
   r = a->hZBuffer;
   dev->zs = r;
   pipe_resource_reference(&dev->fb.zsbuf.texture, r ? r->res : NULL);
   if (r && r->res) {
      dev->fb.zsbuf.format = r->res->format;
      dev->fb.zsbuf.nr_samples = r->res->nr_samples > 1 ? r->res->nr_samples : 0;
      dev->fb.zsbuf.level = 0;
      dev->fb.zsbuf.first_layer = dev->fb.zsbuf.last_layer = 0;
   }
   update_fb_size(dev);
   dev->fb_dirty = true;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_create_vertex_shader_decl(HANDLE device, D3DDDIARG_CREATEVERTEXSHADERDECL *a,
                               CONST D3DDDIVERTEXELEMENT *el)
{
   struct d3d9_vdecl *d;
   unsigned i;

   (void)device;
   if (!a || !el || a->NumVertexElements > 16)
      return E_INVALIDARG;
   d = calloc(1, sizeof(*d));
   if (!d)
      return E_OUTOFMEMORY;
   d->count = a->NumVertexElements;
   for (i = 0; i < d->count; i++) {
      d->el[i].stream = el[i].Stream;
      d->el[i].offset = el[i].Offset;
      d->el[i].type = el[i].Type;
      d->el[i].usage = el[i].Usage;
      d->el[i].usage_index = el[i].UsageIndex;
   }
   a->ShaderHandle = d;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_delete_vertex_shader_decl(HANDLE device, HANDLE handle)
{
   struct d3d9_device *dev = dev_from(device);

   if (dev && dev->vdecl == handle) {
      dev->vdecl = NULL;
      dev->velems_dirty = true;
   }
   free(handle);
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_vertex_shader_decl(HANDLE device, HANDLE handle)
{
   struct d3d9_device *dev = dev_from(device);

   if (!dev)
      return E_INVALIDARG;
   dev->vdecl = handle;
   dev->velems_dirty = true;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_stream_source(HANDLE device, CONST D3DDDIARG_SETSTREAMSOURCE *a)
{
   struct d3d9_device *dev = dev_from(device);

   if (!dev || !a || a->Stream >= D3D9_MAX_STREAMS)
      return E_INVALIDARG;
   dev->stream[a->Stream].res = a->hVertexBuffer;
   dev->stream[a->Stream].user = NULL;
   dev->stream[a->Stream].offset = a->Offset;
   dev->stream[a->Stream].stride = a->Stride;
   dev->velems_dirty = true;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_stream_source_um(HANDLE device, CONST D3DDDIARG_SETSTREAMSOURCEUM *a, CONST VOID *data)
{
   struct d3d9_device *dev = dev_from(device);

   if (!dev || !a || a->Stream >= D3D9_MAX_STREAMS)
      return E_INVALIDARG;
   dev->stream[a->Stream].res = NULL;
   dev->stream[a->Stream].user = data;
   dev->stream[a->Stream].offset = 0;
   dev->stream[a->Stream].stride = a->Stride;
   dev->velems_dirty = true;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_stream_source_freq(HANDLE device, CONST D3DDDIARG_SETSTREAMSOURCEFREQ *a)
{
   struct d3d9_device *dev = SoftGpuUmGetBackendContext(device);

   if (!dev || a->Stream >= D3D9_MAX_STREAMS)
      return E_INVALIDARG;
   dev->freq[a->Stream] = a->Divider;
   dev->velems_dirty = true;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_indices(HANDLE device, CONST D3DDDIARG_SETINDICES *a)
{
   struct d3d9_device *dev = dev_from(device);

   if (!dev || !a)
      return E_INVALIDARG;
   dev->index.res = a->hIndexBuffer;
   dev->index.user = NULL;
   dev->index.stride = a->Stride;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_indices_um(HANDLE device, UINT stride, CONST VOID *data)
{
   struct d3d9_device *dev = dev_from(device);

   if (!dev)
      return E_INVALIDARG;
   dev->index.res = NULL;
   dev->index.user = data;
   dev->index.stride = stride;
   return S_OK;
}

static enum pipe_format
vertex_format(unsigned type)
{
   static const enum pipe_format map[] = {
      PIPE_FORMAT_R32_FLOAT, PIPE_FORMAT_R32G32_FLOAT,
      PIPE_FORMAT_R32G32B32_FLOAT, PIPE_FORMAT_R32G32B32A32_FLOAT,
      PIPE_FORMAT_B8G8R8A8_UNORM, PIPE_FORMAT_R8G8B8A8_USCALED,
      PIPE_FORMAT_R16G16_SSCALED, PIPE_FORMAT_R16G16B16A16_SSCALED,
      PIPE_FORMAT_R8G8B8A8_UNORM, PIPE_FORMAT_R16G16_SNORM,
      PIPE_FORMAT_R16G16B16A16_SNORM, PIPE_FORMAT_R16G16_UNORM,
      PIPE_FORMAT_R16G16B16A16_UNORM, PIPE_FORMAT_R10G10B10X2_USCALED,
      PIPE_FORMAT_R10G10B10X2_SNORM, PIPE_FORMAT_R16G16_FLOAT,
      PIPE_FORMAT_R16G16B16A16_FLOAT,
   };

   return type < ARRAY_SIZE(map) ? map[type] : PIPE_FORMAT_NONE;
}

static void
bind_samplers(struct d3d9_device *dev)
{
   struct pipe_context *pipe = dev->pipe;
   void *states[D3D9_MAX_SAMPLERS];
   unsigned i;

   for (i = 0; i < D3D9_MAX_SAMPLERS; i++) {
      static const unsigned wrap[] = {
         PIPE_TEX_WRAP_REPEAT, PIPE_TEX_WRAP_REPEAT, PIPE_TEX_WRAP_MIRROR_REPEAT,
         PIPE_TEX_WRAP_CLAMP_TO_EDGE, PIPE_TEX_WRAP_CLAMP_TO_BORDER,
         PIPE_TEX_WRAP_MIRROR_CLAMP_TO_EDGE,
      };
      const uint32_t *t = dev->tss[i];
      struct pipe_sampler_state s;
      uint32_t c = t[TSS_BORDERCOLOR];

      memset(&s, 0, sizeof(s));
      s.wrap_s = t[TSS_ADDRESSU] < ARRAY_SIZE(wrap) ? wrap[t[TSS_ADDRESSU]] : PIPE_TEX_WRAP_REPEAT;
      s.wrap_t = t[TSS_ADDRESSV] < ARRAY_SIZE(wrap) ? wrap[t[TSS_ADDRESSV]] : PIPE_TEX_WRAP_REPEAT;
      s.wrap_r = t[TSS_ADDRESSW] < ARRAY_SIZE(wrap) ? wrap[t[TSS_ADDRESSW]] : PIPE_TEX_WRAP_REPEAT;
      s.mag_img_filter = t[TSS_MAGFILTER] >= 2 ? PIPE_TEX_FILTER_LINEAR : PIPE_TEX_FILTER_NEAREST;
      s.min_img_filter = t[TSS_MINFILTER] >= 2 ? PIPE_TEX_FILTER_LINEAR : PIPE_TEX_FILTER_NEAREST;
      s.min_mip_filter = t[TSS_MIPFILTER] == 0 ? PIPE_TEX_MIPFILTER_NONE :
                         t[TSS_MIPFILTER] == 1 ? PIPE_TEX_MIPFILTER_NEAREST :
                                                 PIPE_TEX_MIPFILTER_LINEAR;
      s.max_anisotropy = (t[TSS_MINFILTER] == 3 || t[TSS_MAGFILTER] == 3)
                            ? MIN2(MAX2(t[TSS_MAXANISOTROPY], 1), 16) : 0;
      s.lod_bias = as_float(t[TSS_MIPMAPLODBIAS]);
      s.min_lod = (float)t[TSS_MAXMIPLEVEL];
      s.max_lod = 1000.0f;
      s.border_color.f[0] = ((c >> 16) & 0xff) / 255.0f;
      s.border_color.f[1] = ((c >> 8) & 0xff) / 255.0f;
      s.border_color.f[2] = (c & 0xff) / 255.0f;
      s.border_color.f[3] = ((c >> 24) & 0xff) / 255.0f;

      if (dev->sampler_cso[i]) {
         pipe->bind_sampler_states(pipe, i < D3D9_PS_SAMPLERS ? MESA_SHADER_FRAGMENT : MESA_SHADER_VERTEX,
                                   i < D3D9_PS_SAMPLERS ? i : i - D3D9_PS_SAMPLERS, 1, &(void *){NULL});
         pipe->delete_sampler_state(pipe, dev->sampler_cso[i]);
      }
      dev->sampler_cso[i] = pipe->create_sampler_state(pipe, &s);
      states[i] = dev->sampler_cso[i];
   }
   pipe->bind_sampler_states(pipe, MESA_SHADER_FRAGMENT, 0, D3D9_PS_SAMPLERS, states);
   pipe->set_sampler_views(pipe, MESA_SHADER_FRAGMENT, 0, D3D9_PS_SAMPLERS, 0, dev->views);
   pipe->bind_sampler_states(pipe, MESA_SHADER_VERTEX, 0, D3D9_VS_SAMPLERS, states + D3D9_PS_SAMPLERS);
   pipe->set_sampler_views(pipe, MESA_SHADER_VERTEX, 0, D3D9_VS_SAMPLERS, 0, dev->views + D3D9_PS_SAMPLERS);
}

static void
bind_blend(struct d3d9_device *dev)
{
   struct pipe_context *pipe = dev->pipe;
   struct pipe_blend_state b;
   struct pipe_blend_color bc;
   struct pipe_rt_blend_state *rt = &b.rt[0];
   uint32_t f = dev->rs[RS_BLENDFACTOR];
   bool sep = dev->rs[RS_SEPARATEALPHABLENDENABLE];
   unsigned i;

   memset(&b, 0, sizeof(b));
   b.max_rt = 0;
   for (i = 0; i < 1; i++) {
      rt->blend_enable = dev->rs[RS_ALPHABLENDENABLE] ? 1 : 0;
      rt->rgb_func = d3d9_convert_blend_op(dev->rs[RS_BLENDOP]);
      rt->rgb_src_factor = d3d9_convert_blend_factor(dev->rs[RS_SRCBLEND]);
      rt->rgb_dst_factor = d3d9_convert_blend_factor(dev->rs[RS_DESTBLEND]);
      rt->alpha_func = sep ? d3d9_convert_blend_op(dev->rs[RS_BLENDOPALPHA]) : rt->rgb_func;
      rt->alpha_src_factor = sep ? d3d9_convert_blend_factor(dev->rs[RS_SRCBLENDALPHA]) : rt->rgb_src_factor;
      rt->alpha_dst_factor = sep ? d3d9_convert_blend_factor(dev->rs[RS_DESTBLENDALPHA]) : rt->rgb_dst_factor;
      rt->colormask = dev->rs[RS_COLORWRITEENABLE] & 0xf;
   }
   if (dev->blend_cso) {
      pipe->bind_blend_state(pipe, NULL);
      pipe->delete_blend_state(pipe, dev->blend_cso);
   }
   dev->blend_cso = pipe->create_blend_state(pipe, &b);
   pipe->bind_blend_state(pipe, dev->blend_cso);

   bc.color[0] = ((f >> 16) & 0xff) / 255.0f;
   bc.color[1] = ((f >> 8) & 0xff) / 255.0f;
   bc.color[2] = (f & 0xff) / 255.0f;
   bc.color[3] = ((f >> 24) & 0xff) / 255.0f;
   pipe->set_blend_color(pipe, &bc);
}

static void
fill_stencil(struct pipe_stencil_state *s, struct d3d9_device *dev, bool front)
{
   s->enabled = dev->rs[RS_STENCILENABLE] ? 1 : 0;
   s->func = d3d9_convert_compare(dev->rs[front ? RS_STENCILFUNC : RS_CCW_STENCILFUNC]);
   s->fail_op = d3d9_convert_stencil_op(dev->rs[front ? RS_STENCILFAIL : RS_CCW_STENCILFAIL]);
   s->zfail_op = d3d9_convert_stencil_op(dev->rs[front ? RS_STENCILZFAIL : RS_CCW_STENCILZFAIL]);
   s->zpass_op = d3d9_convert_stencil_op(dev->rs[front ? RS_STENCILPASS : RS_CCW_STENCILPASS]);
   s->valuemask = dev->rs[RS_STENCILMASK] & 0xff;
   s->writemask = dev->rs[RS_STENCILWRITEMASK] & 0xff;
}

static void
bind_dsa(struct d3d9_device *dev)
{
   struct pipe_context *pipe = dev->pipe;
   struct pipe_depth_stencil_alpha_state d;
   struct pipe_stencil_ref ref;

   memset(&d, 0, sizeof(d));
   d.depth_enabled = dev->rs[RS_ZENABLE] ? 1 : 0;
   d.depth_writemask = dev->rs[RS_ZWRITEENABLE] ? 1 : 0;
   d.depth_func = d3d9_convert_compare(dev->rs[RS_ZFUNC]);
   d.alpha_enabled = dev->rs[RS_ALPHATESTENABLE] ? 1 : 0;
   d.alpha_func = d3d9_convert_compare(dev->rs[RS_ALPHAFUNC]);
   d.alpha_ref_value = (dev->rs[RS_ALPHAREF] & 0xff) / 255.0f;
   fill_stencil(&d.stencil[0], dev, true);
   if (dev->rs[RS_TWOSIDEDSTENCILMODE])
      fill_stencil(&d.stencil[1], dev, false);
   if (dev->dsa_cso) {
      pipe->bind_depth_stencil_alpha_state(pipe, NULL);
      pipe->delete_depth_stencil_alpha_state(pipe, dev->dsa_cso);
   }
   dev->dsa_cso = pipe->create_depth_stencil_alpha_state(pipe, &d);
   pipe->bind_depth_stencil_alpha_state(pipe, dev->dsa_cso);

   ref.ref_value[0] = ref.ref_value[1] = dev->rs[RS_STENCILREF] & 0xff;
   pipe->set_stencil_ref(pipe, ref);
}

static void
bind_rast(struct d3d9_device *dev)
{
   struct pipe_context *pipe = dev->pipe;
   struct pipe_rasterizer_state r;
   unsigned cull = dev->rs[RS_CULLMODE];
   unsigned fill = dev->rs[RS_FILLMODE];
   float bias = as_float(dev->rs[RS_DEPTHBIAS]);
   float slope = as_float(dev->rs[RS_SLOPESCALEDEPTHBIAS]);

   memset(&r, 0, sizeof(r));
   r.cull_face = cull == 2 ? PIPE_FACE_FRONT : cull == 3 ? PIPE_FACE_BACK : PIPE_FACE_NONE;
   r.fill_front = r.fill_back = fill == 1 ? PIPE_POLYGON_MODE_POINT :
                                fill == 2 ? PIPE_POLYGON_MODE_LINE : PIPE_POLYGON_MODE_FILL;
   r.scissor = dev->rs[RS_SCISSORTESTENABLE] ? 1 : 0;
   r.multisample = dev->fb.samples > 1 && dev->rs[RS_MULTISAMPLEANTIALIAS];
   r.half_pixel_center = 1;
   r.bottom_edge_rule = 0;
   r.clip_halfz = 1;
   r.depth_clip_near = r.depth_clip_far = 1;
   r.point_size_per_vertex = 1;
   r.point_quad_rasterization = 1;
   r.line_width = 1.0f;
   r.point_size = 1.0f;
   r.offset_tri = (bias != 0.0f || slope != 0.0f) ? 1 : 0;
   r.offset_units = bias;
   r.offset_scale = slope;
   if (dev->rast_cso) {
      pipe->bind_rasterizer_state(pipe, NULL);
      pipe->delete_rasterizer_state(pipe, dev->rast_cso);
   }
   dev->rast_cso = pipe->create_rasterizer_state(pipe, &r);
   pipe->bind_rasterizer_state(pipe, dev->rast_cso);
   pipe->set_scissor_states(pipe, 0, 1, &dev->scissor);
   pipe->set_sample_mask(pipe, dev->fb.samples > 1 ? dev->rs[RS_MULTISAMPLEMASK] : ~0u);
}

static void
bind_viewport(struct d3d9_device *dev)
{
   struct pipe_viewport_state v;
   float w = (float)dev->vp_w, h = (float)dev->vp_h;

   if (!dev->vp_w || !dev->vp_h) {
      w = (float)dev->fb.width;
      h = (float)dev->fb.height;
   }
   v.scale[0] = w / 2.0f;
   v.scale[1] = -h / 2.0f;
   v.scale[2] = dev->z_max - dev->z_min;
   /* D3D9 pixel centers sit on integer coordinates; Gallium's sit on +0.5. */
   v.translate[0] = w / 2.0f + dev->vp_x + 0.5f;
   v.translate[1] = h / 2.0f + dev->vp_y + 0.5f;
   v.translate[2] = dev->z_min;
   v.swizzle_x = PIPE_VIEWPORT_SWIZZLE_POSITIVE_X;
   v.swizzle_y = PIPE_VIEWPORT_SWIZZLE_POSITIVE_Y;
   v.swizzle_z = PIPE_VIEWPORT_SWIZZLE_POSITIVE_Z;
   v.swizzle_w = PIPE_VIEWPORT_SWIZZLE_POSITIVE_W;
   dev->pipe->set_viewport_states(dev->pipe, 0, 1, &v);
}

static bool
bind_vertex_input(struct d3d9_device *dev)
{
   struct pipe_context *pipe = dev->pipe;
   struct d3d9_shader *vs = dev->shader[0];
   struct pipe_vertex_element el[D3D9_SHADER_MAX_INPUTS];
   struct pipe_vertex_buffer vb[D3D9_MAX_STREAMS];
   unsigned n = 0, i, j, nvb = 0;

   if (!vs || !dev->vdecl)
      return false;
   for (i = 0; i < vs->info.num_inputs; i++)
      n = MAX2(n, vs->info.inputs[i].reg + 1u);
   memset(el, 0, sizeof(el));
   for (i = 0; i < n; i++) {
      el[i].src_format = PIPE_FORMAT_R32G32B32A32_FLOAT;
      el[i].vertex_buffer_index = 0;
   }
   for (i = 0; i < vs->info.num_inputs; i++) {
      const struct d3d9_shader_input *in = &vs->info.inputs[i];

      for (j = 0; j < dev->vdecl->count; j++) {
         if (dev->vdecl->el[j].usage == in->usage && dev->vdecl->el[j].usage_index == in->index) {
            unsigned s = dev->vdecl->el[j].stream;

            el[in->reg].src_offset = dev->vdecl->el[j].offset;
            el[in->reg].src_format = vertex_format(dev->vdecl->el[j].type);
            el[in->reg].vertex_buffer_index = s;
            el[in->reg].src_stride = dev->stream[s].stride;
            if (dev->freq[s] & 0x80000000u)
               el[in->reg].instance_divisor = dev->freq[s] & 0x3fffffffu;
            break;
         }
      }
   }
   for (i = 0; i < n; i++)
      if (el[i].src_format == PIPE_FORMAT_NONE)
         return false;

   if (dev->velems_cso) {
      pipe->bind_vertex_elements_state(pipe, NULL);
      pipe->delete_vertex_elements_state(pipe, dev->velems_cso);
   }
   dev->velems_cso = pipe->create_vertex_elements_state(pipe, n, el);
   pipe->bind_vertex_elements_state(pipe, dev->velems_cso);

   memset(vb, 0, sizeof(vb));
   for (i = 0; i < D3D9_MAX_STREAMS; i++) {
      if (dev->stream[i].res) {
         vb[i].buffer.resource = dev->stream[i].res->res;
         vb[i].buffer_offset = dev->stream[i].offset;
         nvb = i + 1;
      } else if (dev->stream[i].user) {
         vb[i].is_user_buffer = true;
         vb[i].buffer.user = dev->stream[i].user;
         nvb = i + 1;
      }
   }
   pipe->set_vertex_buffers(pipe, nvb, vb);
   return true;
}

static HRESULT
validate(struct d3d9_device *dev)
{
   struct pipe_context *pipe = dev->pipe;

   if (dev->fb_dirty) {
      pipe->set_framebuffer_state(pipe, &dev->fb);
      dev->fb_dirty = false;
   }
   if (dev->vp_dirty) {
      bind_viewport(dev);
      dev->vp_dirty = false;
   }
   if (dev->blend_dirty) {
      bind_blend(dev);
      dev->blend_dirty = false;
   }
   if (dev->dsa_dirty) {
      bind_dsa(dev);
      dev->dsa_dirty = false;
   }
   if (dev->rast_dirty) {
      bind_rast(dev);
      dev->rast_dirty = false;
   }
   if (dev->sampler_dirty) {
      bind_samplers(dev);
      dev->sampler_dirty = false;
   }
   return S_OK;
}

static HRESULT draw_with_shaders(struct d3d9_device *dev, enum mesa_prim mode, unsigned count, bool indexed,
                                 int index_bias, unsigned start, unsigned min_index, unsigned num_vertices);

static HRESULT
draw(struct d3d9_device *dev, D3DPRIMITIVETYPE type, unsigned prim_count, bool indexed,
     int index_bias, unsigned start, unsigned min_index, unsigned num_vertices)
{
   enum mesa_prim mode;
   unsigned count;

   if (!d3d9_convert_primitive(type, prim_count, &mode, &count))
      return E_INVALIDARG;
   if (!dev->fb.nr_cbufs && !dev->fb.zsbuf.texture)
      return S_OK;
   dev->clip_ff = !dev->shader[0];
   if (!dev->shader[0] || !dev->shader[1]) {
      struct d3d9_shader *saved[2] = { dev->shader[0], dev->shader[1] };
      HRESULT hr;

      if (!d3d9_ff_prepare(dev, &dev->shader[0], &dev->shader[1])) {
         dev->shader[0] = saved[0];
         dev->shader[1] = saved[1];
         return E_FAIL;
      }
      hr = draw_with_shaders(dev, mode, count, indexed, index_bias, start, min_index, num_vertices);
      dev->shader[0] = saved[0];
      dev->shader[1] = saved[1];
      return hr;
   }
   return draw_with_shaders(dev, mode, count, indexed, index_bias, start, min_index, num_vertices);
}

static HRESULT
draw_with_shaders(struct d3d9_device *dev, enum mesa_prim mode, unsigned count, bool indexed,
                  int index_bias, unsigned start, unsigned min_index, unsigned num_vertices)
{
   struct pipe_context *pipe = dev->pipe;
   struct pipe_draw_info info;
   struct pipe_draw_start_count_bias d;
   unsigned clip;

   validate(dev);
   if (!bind_vertex_input(dev))
      return E_FAIL;
   clip = dev->rs[RS_CLIPPLANEENABLE] & ((1u << D3D9_CB_CLIP_COUNT) - 1);
   if (clip) {
      d3d9_ff_clip_upload(dev, dev->clip_ff);
      dev->constants_dirty[0] = true;
   }
   d3d9_shaders_flush_constants(dev);
   pipe->bind_vs_state(pipe, d3d9_shader_cso(dev, dev->shader[0], clip));
   pipe->bind_fs_state(pipe, d3d9_shader_cso(dev, dev->shader[1], clip));

   memset(&info, 0, sizeof(info));
   info.mode = mode;
   info.instance_count = 1;
   if ((dev->freq[0] & 0x40000000u) && (dev->freq[0] & 0x3fffffffu))
      info.instance_count = dev->freq[0] & 0x3fffffffu;
   d.start = start;
   d.count = count;
   d.index_bias = index_bias;
   if (indexed) {
      if (!dev->index.res && !dev->index.user)
         return E_FAIL;
      info.index_size = dev->index.stride;
      info.has_user_indices = dev->index.res == NULL;
      if (info.has_user_indices)
         info.index.user = dev->index.user;
      else
         info.index.resource = dev->index.res->res;
      info.index_bounds_valid = true;
      info.min_index = min_index;
      info.max_index = min_index + (num_vertices ? num_vertices - 1 : 0);
   }
   pipe->draw_vbo(pipe, &info, 0, NULL, &d, 1);
   return S_OK;
}

static HRESULT APIENTRY
d3d9_draw_primitive(HANDLE device, CONST D3DDDIARG_DRAWPRIMITIVE *a, CONST UINT *flat)
{
   struct d3d9_device *dev = dev_from(device);

   (void)flat;
   if (!dev || !a)
      return E_INVALIDARG;
   return draw(dev, a->PrimitiveType, a->PrimitiveCount, false, 0, a->VStart, 0, 0);
}

static HRESULT APIENTRY
d3d9_draw_indexed_primitive(HANDLE device, CONST D3DDDIARG_DRAWINDEXEDPRIMITIVE *a)
{
   struct d3d9_device *dev = dev_from(device);

   if (!dev || !a)
      return E_INVALIDARG;
   return draw(dev, a->PrimitiveType, a->PrimitiveCount, true, a->BaseVertexIndex,
               a->StartIndex, a->MinIndex, a->NumVertices);
}

static HRESULT APIENTRY
d3d9_draw_primitive2(HANDLE device, CONST D3DDDIARG_DRAWPRIMITIVE2 *a)
{
   struct d3d9_device *dev = dev_from(device);
   unsigned stride;

   if (!dev || !a)
      return E_INVALIDARG;
   stride = dev->stream[0].stride;
   if (!stride)
      return E_FAIL;
   return draw(dev, a->PrimitiveType, a->PrimitiveCount, false, 0,
               a->FirstVertexOffset / stride, 0, 0);
}

static HRESULT APIENTRY
d3d9_draw_indexed_primitive2(HANDLE device, CONST D3DDDIARG_DRAWINDEXEDPRIMITIVE2 *a,
                             UINT indices_size, CONST VOID *indices, CONST UINT *flat)
{
   struct d3d9_device *dev = dev_from(device);
   unsigned stride;

   (void)flat;
   if (!dev || !a)
      return E_INVALIDARG;
   if (indices) {
      dev->index.res = NULL;
      dev->index.user = indices;
      dev->index.stride = indices_size;
   }
   stride = dev->stream[0].stride;
   if (!stride || !dev->index.stride)
      return E_FAIL;
   return draw(dev, a->PrimitiveType, a->PrimitiveCount, true,
               a->BaseVertexOffset / (int)stride,
               a->StartIndexOffset / dev->index.stride, a->MinIndex, a->NumVertices);
}

static HRESULT APIENTRY
d3d9_clear(HANDLE device, CONST D3DDDIARG_CLEAR *a, UINT num_rects, CONST RECT *rects)
{
   struct d3d9_device *dev = dev_from(device);
   struct pipe_context *pipe;
   union pipe_color_union c;
   unsigned buffers = 0, i;

   if (!dev || !a)
      return E_INVALIDARG;
   pipe = dev->pipe;
   validate(dev);
   if ((a->Flags & 1) && dev->fb.nr_cbufs)
      buffers |= PIPE_CLEAR_COLOR0;
   if ((a->Flags & 2) && dev->fb.zsbuf.texture)
      buffers |= PIPE_CLEAR_DEPTH;
   if ((a->Flags & 4) && dev->fb.zsbuf.texture)
      buffers |= PIPE_CLEAR_STENCIL;
   if (!buffers)
      return S_OK;
   c.f[0] = ((a->FillColor >> 16) & 0xff) / 255.0f;
   c.f[1] = ((a->FillColor >> 8) & 0xff) / 255.0f;
   c.f[2] = (a->FillColor & 0xff) / 255.0f;
   c.f[3] = ((a->FillColor >> 24) & 0xff) / 255.0f;

   if (!num_rects || !rects) {
      pipe->clear(pipe, buffers, 0xf, 0xff, NULL, &c, a->FillDepth, a->FillStencil);
      return S_OK;
   }
   for (i = 0; i < num_rects; i++) {
      struct pipe_scissor_state s;

      s.minx = MAX2(rects[i].left, 0);
      s.miny = MAX2(rects[i].top, 0);
      s.maxx = MAX2(rects[i].right, 0);
      s.maxy = MAX2(rects[i].bottom, 0);
      pipe->clear(pipe, buffers, 0xf, 0xff, &s, &c, a->FillDepth, a->FillStencil);
   }
   return S_OK;
}

void
d3d9_state_install(D3DDDI_DEVICEFUNCS *f)
{
   f->pfnSetRenderState = d3d9_set_render_state;
   f->pfnSetTextureStageState = d3d9_set_texture_stage_state;
   f->pfnSetTexture = d3d9_set_texture;
   f->pfnSetViewport = d3d9_set_viewport;
   f->pfnSetZRange = d3d9_set_zrange;
   f->pfnSetScissorRect = d3d9_set_scissor_rect;
   f->pfnSetRenderTarget = d3d9_set_render_target;
   f->pfnSetDepthStencil = d3d9_set_depth_stencil;
   f->pfnCreateVertexShaderDecl = d3d9_create_vertex_shader_decl;
   f->pfnDeleteVertexShaderDecl = d3d9_delete_vertex_shader_decl;
   f->pfnSetVertexShaderDecl = d3d9_set_vertex_shader_decl;
   f->pfnSetStreamSource = d3d9_set_stream_source;
   f->pfnSetStreamSourceUm = d3d9_set_stream_source_um;
   f->pfnSetStreamSourceFreq = d3d9_set_stream_source_freq;
   f->pfnSetIndices = d3d9_set_indices;
   f->pfnSetIndicesUm = d3d9_set_indices_um;
   f->pfnDrawPrimitive = d3d9_draw_primitive;
   f->pfnDrawIndexedPrimitive = d3d9_draw_indexed_primitive;
   f->pfnDrawPrimitive2 = d3d9_draw_primitive2;
   f->pfnDrawIndexedPrimitive2 = d3d9_draw_indexed_primitive2;
   f->pfnClear = d3d9_clear;
}
