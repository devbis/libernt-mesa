/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 fixed-function emulation: state, constants and generated shaders
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windows.h>
#include <d3dkmthk.h>
#include <d3dumddi.h>

#include "pipe/p_context.h"
#include "softgpuum_backend.h"
#include "d3d9_device.h"
#include "d3d9_ff_gen.h"

#define XFORM_VIEW 2
#define XFORM_PROJECTION 3
#define XFORM_WORLD 256
#define XFORM_TEXTURE0 16

#define XSLOT_WORLD 0
#define XSLOT_VIEW 1
#define XSLOT_PROJ 2
#define XSLOT_TEX0 3

#define USAGE_NORMAL 3
#define USAGE_TEXCOORD 5
#define USAGE_POSITIONT 9
#define USAGE_COLOR 10

enum {
   RS_CLIPPLANEENABLE = 152, RS_FOGENABLE = 28, RS_SPECULARENABLE = 29, RS_FOGCOLOR = 34, RS_FOGTABLEMODE = 35,
   RS_FOGSTART = 36, RS_FOGEND = 37, RS_FOGDENSITY = 38, RS_RANGEFOGENABLE = 48,
   RS_TEXTUREFACTOR = 60, RS_LIGHTING = 137, RS_AMBIENT = 139, RS_FOGVERTEXMODE = 140,
   RS_COLORVERTEX = 141, RS_LOCALVIEWER = 142, RS_NORMALIZENORMALS = 143,
   RS_DIFFUSEMATERIALSOURCE = 145, RS_SPECULARMATERIALSOURCE = 146,
   RS_AMBIENTMATERIALSOURCE = 147, RS_EMISSIVEMATERIALSOURCE = 148,
};

enum {
   TSS_COLOROP = 1, TSS_COLORARG1 = 2, TSS_COLORARG2 = 3, TSS_ALPHAOP = 4, TSS_ALPHAARG1 = 5,
   TSS_ALPHAARG2 = 6, TSS_TEXCOORDINDEX = 11, TSS_TEXTURETRANSFORMFLAGS = 24,
   TSS_BUMPENVMAT00 = 7, TSS_BUMPENVMAT01 = 8, TSS_BUMPENVMAT10 = 9, TSS_BUMPENVMAT11 = 10,
   TSS_BUMPENVLSCALE = 22, TSS_BUMPENVLOFFSET = 23, TSS_COLORARG0 = 26, TSS_ALPHAARG0 = 27, TSS_RESULTARG = 28, TSS_CONSTANT = 32,
};

#define TOP_DISABLE 1
#define TOP_MODULATE 4
#define TOP_SELECTARG1 2
#define TOP_PREMODULATE 17
#define TOP_LAST 26
#define TA_DIFFUSE 0
#define TA_CURRENT 1
#define TA_TEXTURE 2
#define TA_TEMP 5

#define LOG2E 1.442695f

struct d3d9_ff_entry
{
   struct d3d9_ff_key key;
   struct d3d9_shader *vs, *ps;
};

static float
bits_f(uint32_t v)
{
   float f;

   memcpy(&f, &v, sizeof(f));
   return f;
}

static uint32_t
f_bits(float f)
{
   uint32_t v;

   memcpy(&v, &f, sizeof(v));
   return v;
}

static float *
xform_slot(struct d3d9_device *dev, unsigned type)
{
   if (type == XFORM_VIEW)
      return dev->xform[XSLOT_VIEW];
   if (type == XFORM_PROJECTION)
      return dev->xform[XSLOT_PROJ];
   if (type == XFORM_WORLD)
      return dev->xform[XSLOT_WORLD];
   if (type >= XFORM_TEXTURE0 && type < XFORM_TEXTURE0 + 8)
      return dev->xform[XSLOT_TEX0 + (type - XFORM_TEXTURE0)];
   return NULL;
}

static void
mat_mul(const float *a, const float *b, float *out)
{
   float t[16];

   for (unsigned r = 0; r < 4; r++)
      for (unsigned c = 0; c < 4; c++)
         t[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] + a[r * 4 + 1] * b[1 * 4 + c] +
                        a[r * 4 + 2] * b[2 * 4 + c] + a[r * 4 + 3] * b[3 * 4 + c];
   memcpy(out, t, sizeof(t));
}

static void
mat_identity(float *m)
{
   memset(m, 0, sizeof(float) * 16);
   for (unsigned j = 0; j < 4; j++)
      m[j * 5] = 1.0f;
}

static void
inverse3(const float *m, float out[9])
{
   float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
   float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);

   if (fabsf(det) < 1e-12f) {
      memset(out, 0, sizeof(float) * 9);
      out[0] = out[4] = out[8] = 1.0f;
      return;
   }
   det = 1.0f / det;
   out[0] = (e * i - f * h) * det;
   out[1] = (c * h - b * i) * det;
   out[2] = (b * f - c * e) * det;
   out[3] = (f * g - d * i) * det;
   out[4] = (a * i - c * g) * det;
   out[5] = (c * d - a * f) * det;
   out[6] = (d * h - e * g) * det;
   out[7] = (b * g - a * h) * det;
   out[8] = (a * e - b * d) * det;
}

static HRESULT APIENTRY
d3d9_set_transform(HANDLE device, CONST D3DDDIARG_SETTRANSFORM *a)
{
   struct d3d9_device *dev = SoftGpuUmGetBackendContext(device);
   float *m = dev ? xform_slot(dev, a->TransformType) : NULL;

   if (m)
      memcpy(m, &a->Matrix, sizeof(float) * 16);
   return S_OK;
}

static HRESULT APIENTRY
d3d9_multiply_transform(HANDLE device, CONST D3DDDIARG_MULTIPLYTRANSFORM *a)
{
   struct d3d9_device *dev = SoftGpuUmGetBackendContext(device);
   float *m = dev ? xform_slot(dev, a->TransformType) : NULL;

   if (m)
      mat_mul((const float *)&a->Matrix, m, m);
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_clip_plane(HANDLE device, CONST D3DDDIARG_SETCLIPPLANE *a)
{
   struct d3d9_device *dev = SoftGpuUmGetBackendContext(device);

   if (!dev || a->Index >= D3D9_CB_CLIP_COUNT)
      return S_OK;
   memcpy(dev->clip_plane[a->Index], a->Plane, sizeof(a->Plane));
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_material(HANDLE device, CONST D3DDDIARG_SETMATERIAL *a)
{
   struct d3d9_device *dev = SoftGpuUmGetBackendContext(device);

   if (dev)
      dev->material = *a;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_create_light(HANDLE device, CONST D3DDDIARG_CREATELIGHT *a)
{
   struct d3d9_device *dev = SoftGpuUmGetBackendContext(device);

   if (dev && a->Index < D3D9_FF_LIGHTS)
      memset(&dev->light[a->Index], 0, sizeof(dev->light[a->Index]));
   return S_OK;
}

static HRESULT APIENTRY
d3d9_destroy_light(HANDLE device, CONST D3DDDIARG_DESTROYLIGHT *a)
{
   struct d3d9_device *dev = SoftGpuUmGetBackendContext(device);

   if (dev && a->Index < D3D9_FF_LIGHTS)
      memset(&dev->light[a->Index], 0, sizeof(dev->light[a->Index]));
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_light(HANDLE device, CONST D3DDDIARG_SETLIGHT *a, CONST D3DDDI_LIGHT *l)
{
   struct d3d9_device *dev = SoftGpuUmGetBackendContext(device);

   if (!dev || a->Index >= D3D9_FF_LIGHTS)
      return S_OK;
   if (a->DataType == D3DDDI_SETLIGHT_ENABLE) {
      dev->light[a->Index].enabled = true;
   } else if (a->DataType == D3DDDI_SETLIGHT_DISABLE) {
      dev->light[a->Index].enabled = false;
   } else if (l) {
      dev->light[a->Index].defined = true;
      dev->light[a->Index].data = *l;
   }
   return S_OK;
}

void
d3d9_ff_init(struct d3d9_device *dev)
{
   for (unsigned i = 0; i < D3D9_FF_XFORMS; i++)
      mat_identity(dev->xform[i]);
   memset(dev->light, 0, sizeof(dev->light));
   memset(&dev->material, 0, sizeof(dev->material));
   dev->material.Diffuse.r = dev->material.Diffuse.g = dev->material.Diffuse.b = dev->material.Diffuse.a = 1.0f;

   for (unsigned s = 0; s < D3D9_FF_STAGES; s++) {
      dev->tss[s][TSS_COLOROP] = s ? TOP_DISABLE : TOP_MODULATE;
      dev->tss[s][TSS_COLORARG1] = TA_TEXTURE;
      dev->tss[s][TSS_COLORARG2] = TA_CURRENT;
      dev->tss[s][TSS_ALPHAOP] = s ? TOP_DISABLE : TOP_SELECTARG1;
      dev->tss[s][TSS_ALPHAARG1] = TA_TEXTURE;
      dev->tss[s][TSS_ALPHAARG2] = TA_CURRENT;
      dev->tss[s][TSS_COLORARG0] = TA_CURRENT;
      dev->tss[s][TSS_ALPHAARG0] = TA_CURRENT;
      dev->tss[s][TSS_RESULTARG] = TA_CURRENT;
      dev->tss[s][TSS_TEXCOORDINDEX] = s;
      dev->tss[s][TSS_TEXTURETRANSFORMFLAGS] = 0;
   }
   dev->rs[RS_LIGHTING] = 1;
   dev->rs[RS_COLORVERTEX] = 1;
   dev->rs[RS_LOCALVIEWER] = 1;
   dev->rs[RS_DIFFUSEMATERIALSOURCE] = 1;
   dev->rs[RS_SPECULARMATERIALSOURCE] = 2;
   dev->rs[RS_AMBIENTMATERIALSOURCE] = 0;
   dev->rs[RS_EMISSIVEMATERIALSOURCE] = 0;
   dev->rs[RS_FOGSTART] = f_bits(0.0f);
   dev->rs[RS_FOGEND] = f_bits(1.0f);
   dev->rs[RS_FOGDENSITY] = f_bits(1.0f);
   dev->rs[RS_TEXTUREFACTOR] = 0xFFFFFFFFu;
}

void
d3d9_ff_fini(struct d3d9_device *dev)
{
   for (unsigned i = 0; i < dev->ff_count; i++) {
      if (dev->ff_cache[i].vs)
         d3d9_shader_destroy(dev, dev->ff_cache[i].vs);
      if (dev->ff_cache[i].ps)
         d3d9_shader_destroy(dev, dev->ff_cache[i].ps);
   }
   free(dev->ff_cache);
   dev->ff_cache = NULL;
   dev->ff_count = dev->ff_cap = 0;
}

void
d3d9_ff_install(D3DDDI_DEVICEFUNCS *f)
{
   f->pfnSetTransform = d3d9_set_transform;
   f->pfnMultiplyTransform = d3d9_multiply_transform;
   f->pfnSetMaterial = d3d9_set_material;
   f->pfnSetClipPlane = d3d9_set_clip_plane;
   f->pfnSetLight = d3d9_set_light;
   f->pfnCreateLight = d3d9_create_light;
   f->pfnDestroyLight = d3d9_destroy_light;
}

static unsigned
sampler_kind(const struct d3d9_resource *r)
{
   if (r->res->target == PIPE_TEXTURE_CUBE)
      return 3;
   if (r->res->target == PIPE_TEXTURE_3D)
      return 4;
   return 2;
}

static bool
stage_uses_texture(const uint32_t *t)
{
   if (t[TSS_COLOROP] == 22 || t[TSS_COLOROP] == 23)
      return true;
   if (t[TSS_COLOROP] == 13 || t[TSS_COLOROP] == 15 || t[TSS_ALPHAOP] == 13 || t[TSS_ALPHAOP] == 15)
      return true;
   return (t[TSS_COLORARG0] & 0xF) == TA_TEXTURE || (t[TSS_COLORARG1] & 0xF) == TA_TEXTURE ||
          (t[TSS_COLORARG2] & 0xF) == TA_TEXTURE || (t[TSS_ALPHAARG0] & 0xF) == TA_TEXTURE ||
          (t[TSS_ALPHAARG1] & 0xF) == TA_TEXTURE || (t[TSS_ALPHAARG2] & 0xF) == TA_TEXTURE;
}

static void
build_key(struct d3d9_device *dev, struct d3d9_ff_key *k)
{
   bool off = false;

   memset(k, 0, sizeof(*k));
   if (dev->vdecl) {
      for (unsigned i = 0; i < dev->vdecl->count; i++) {
         unsigned u = dev->vdecl->el[i].usage, idx = dev->vdecl->el[i].usage_index;

         if (u == USAGE_POSITIONT)
            k->rhw = 1;
         else if (u == USAGE_NORMAL && idx == 0)
            k->has_normal = 1;
         else if (u == USAGE_COLOR && idx == 0)
            k->has_color0 = 1;
         else if (u == USAGE_COLOR && idx == 1)
            k->has_color1 = 1;
         else if (u == USAGE_TEXCOORD && idx < 8)
            k->tc_mask |= 1u << idx;
      }
   }

   k->lighting = !k->rhw && dev->rs[RS_LIGHTING];
   k->normalize = dev->rs[RS_NORMALIZENORMALS] != 0;
   k->local_viewer = dev->rs[RS_LOCALVIEWER] != 0;
   k->specular_enable = dev->rs[RS_SPECULARENABLE] && (k->lighting || k->has_color1);
   k->specular_used = k->specular_enable;
   if (dev->rs[RS_COLORVERTEX]) {
      k->mat_src[0] = dev->rs[RS_AMBIENTMATERIALSOURCE] & 3;
      k->mat_src[1] = dev->rs[RS_DIFFUSEMATERIALSOURCE] & 3;
      k->mat_src[2] = dev->rs[RS_SPECULARMATERIALSOURCE] & 3;
      k->mat_src[3] = dev->rs[RS_EMISSIVEMATERIALSOURCE] & 3;
   }
   if (k->lighting) {
      for (unsigned i = 0; i < D3D9_FF_LIGHTS; i++) {
         if (dev->light[i].enabled && dev->light[i].defined)
            k->light_type[k->num_lights++] = (uint8_t)dev->light[i].data.Type;
      }
   }
   if (dev->rs[RS_FOGENABLE]) {
      if (dev->rs[RS_FOGTABLEMODE] <= D3D9_FF_FOG_LINEAR)
         k->fog_table = (uint8_t)dev->rs[RS_FOGTABLEMODE];
      if (!k->fog_table && dev->rs[RS_FOGVERTEXMODE] <= D3D9_FF_FOG_LINEAR)
         k->fog_vertex = (uint8_t)dev->rs[RS_FOGVERTEXMODE];
      k->range_fog = dev->rs[RS_RANGEFOGENABLE] != 0;
   }

   for (unsigned s = 0; s < D3D9_FF_STAGES && !off; s++) {
      const uint32_t *t = dev->tss[s];
      struct d3d9_ff_stage *st = &k->stage[s];
      unsigned op = t[TSS_COLOROP], flags = t[TSS_TEXTURETRANSFORMFLAGS], idx = t[TSS_TEXCOORDINDEX] & 0xFFFF;

      if (op == TOP_DISABLE || op == 0) {
         off = true;
         continue;
      }
      if (op == TOP_PREMODULATE)
         op = TOP_MODULATE;
      if (op > TOP_LAST) {
         st->colorop = D3D9_FF_STAGE_SKIP;
         continue;
      }
      st->colorop = (uint8_t)op;
      st->alphaop = (uint8_t)(t[TSS_ALPHAOP] <= TOP_LAST ? t[TSS_ALPHAOP] : TOP_DISABLE);
      st->colorarg[0] = (uint8_t)t[TSS_COLORARG0];
      st->colorarg[1] = (uint8_t)t[TSS_COLORARG1];
      st->colorarg[2] = (uint8_t)t[TSS_COLORARG2];
      st->alphaarg[0] = (uint8_t)t[TSS_ALPHAARG0];
      st->alphaarg[1] = (uint8_t)t[TSS_ALPHAARG1];
      st->alphaarg[2] = (uint8_t)t[TSS_ALPHAARG2];
      st->result_temp = (t[TSS_RESULTARG] & 0xF) == TA_TEMP;
      st->texcoord_index = (uint8_t)(idx < 8 ? idx : 0);
      st->gen = (uint8_t)((t[TSS_TEXCOORDINDEX] >> 16) & 7);
      if (st->gen > 4 || k->rhw)
         st->gen = 0;
      st->xform_count = (uint8_t)(flags & 0xFF);
      if (st->xform_count > 4)
         st->xform_count = 4;
      st->projected = (flags & 0x100) != 0;
      if (stage_uses_texture(t)) {
         if (dev->textures[s])
            st->sampler = (uint8_t)sampler_kind(dev->textures[s]);
         else
            st->colorop = D3D9_FF_STAGE_SKIP;
      }
   }
}

static void
put_color(float *c, uint32_t argb)
{
   c[0] = ((argb >> 16) & 0xFF) / 255.0f;
   c[1] = ((argb >> 8) & 0xFF) / 255.0f;
   c[2] = (argb & 0xFF) / 255.0f;
   c[3] = ((argb >> 24) & 0xFF) / 255.0f;
}

static void
put_cv(float *c, const D3DCOLORVALUE *v)
{
   c[0] = v->r;
   c[1] = v->g;
   c[2] = v->b;
   c[3] = v->a;
}

static void
fog_consts(struct d3d9_device *dev, float *c)
{
   float start = bits_f(dev->rs[RS_FOGSTART]), end = bits_f(dev->rs[RS_FOGEND]);
   float density = bits_f(dev->rs[RS_FOGDENSITY]), span = end - start;

   if (fabsf(span) < 1e-12f)
      span = 1e-12f;
   c[0] = end / span;
   c[1] = -1.0f / span;
   c[2] = -density * LOG2E;
   c[3] = -density * density * LOG2E;
}

static void
norm3(float *v)
{
   float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);

   if (l > 1e-20f) {
      v[0] /= l;
      v[1] /= l;
      v[2] /= l;
   }
}

static void
upload_light(struct d3d9_device *dev, const D3DDDI_LIGHT *l, float (*c)[4])
{
   const float *v = dev->xform[XSLOT_VIEW];
   float p[3] = { l->Position.x, l->Position.y, l->Position.z };
   float d[3] = { l->Direction.x, l->Direction.y, l->Direction.z };
   float tp[3], td[3], range = l->Range > 0.0f ? l->Range : FLT_MAX, den;

   for (unsigned j = 0; j < 3; j++) {
      tp[j] = p[0] * v[j] + p[1] * v[4 + j] + p[2] * v[8 + j] + v[12 + j];
      td[j] = d[0] * v[j] + d[1] * v[4 + j] + d[2] * v[8 + j];
   }
   norm3(td);
   if (l->Type == 3) {
      c[0][0] = -td[0];
      c[0][1] = -td[1];
      c[0][2] = -td[2];
   } else {
      c[0][0] = tp[0];
      c[0][1] = tp[1];
      c[0][2] = tp[2];
   }
   c[0][3] = 0.0f;
   put_cv(c[1], &l->Diffuse);
   put_cv(c[2], &l->Specular);
   put_cv(c[3], &l->Ambient);
   c[4][0] = l->Attenuation0;
   c[4][1] = l->Attenuation1;
   c[4][2] = l->Attenuation2;
   c[4][3] = range;
   den = cosf(l->Theta * 0.5f) - cosf(l->Phi * 0.5f);
   if (den < 1e-4f)
      den = 1e-4f;
   c[5][0] = l->Falloff;
   c[5][1] = cosf(l->Phi * 0.5f);
   c[5][2] = cosf(l->Theta * 0.5f);
   c[5][3] = 1.0f / den;
   c[6][0] = td[0];
   c[6][1] = td[1];
   c[6][2] = td[2];
   c[6][3] = 0.0f;
}

static void
upload_vs_constants(struct d3d9_device *dev, const struct d3d9_ff_key *k)
{
   float (*c)[4] = dev->constants[0];
   float wv[16], wvp[16], inv[9];

   mat_mul(dev->xform[XSLOT_WORLD], dev->xform[XSLOT_VIEW], wv);
   mat_mul(wv, dev->xform[XSLOT_PROJ], wvp);
   for (unsigned i = 0; i < 4; i++)
      for (unsigned j = 0; j < 4; j++)
         c[D3D9_FF_VS_C_WVP + i][j] = wvp[j * 4 + i];
   c[D3D9_FF_VS_C_VP][0] = dev->vp_w ? 2.0f / dev->vp_w : 0.0f;
   c[D3D9_FF_VS_C_VP][1] = dev->vp_h ? -2.0f / dev->vp_h : 0.0f;
   c[D3D9_FF_VS_C_VP][2] = -1.0f;
   c[D3D9_FF_VS_C_VP][3] = 1.0f;
   for (unsigned j = 0; j < 4; j++) {
      c[D3D9_FF_VS_C_ONES][j] = 1.0f;
      c[D3D9_FF_VS_C_ZEROS][j] = 0.0f;
      c[D3D9_FF_VS_C_Z1][j] = j == 2 ? 1.0f : 0.0f;
   }
   for (unsigned i = 0; i < 3; i++)
      for (unsigned j = 0; j < 4; j++)
         c[D3D9_FF_VS_C_WV + i][j] = wv[j * 4 + i];
   inverse3(wv, inv);
   for (unsigned i = 0; i < 3; i++) {
      c[D3D9_FF_VS_C_NM + i][0] = inv[i * 3 + 0];
      c[D3D9_FF_VS_C_NM + i][1] = inv[i * 3 + 1];
      c[D3D9_FF_VS_C_NM + i][2] = inv[i * 3 + 2];
      c[D3D9_FF_VS_C_NM + i][3] = 0.0f;
   }
   fog_consts(dev, c[D3D9_FF_VS_C_FOG]);
   put_color(c[D3D9_FF_VS_C_GAMB], dev->rs[RS_AMBIENT]);
   put_cv(c[D3D9_FF_VS_C_MAT + 0], &dev->material.Ambient);
   put_cv(c[D3D9_FF_VS_C_MAT + 1], &dev->material.Diffuse);
   put_cv(c[D3D9_FF_VS_C_MAT + 2], &dev->material.Specular);
   put_cv(c[D3D9_FF_VS_C_MAT + 3], &dev->material.Emissive);
   c[D3D9_FF_VS_C_MISC][0] = dev->material.Power;
   c[D3D9_FF_VS_C_MISC][1] = -2.0f;
   c[D3D9_FF_VS_C_MISC][2] = 0.5f;
   c[D3D9_FF_VS_C_MISC][3] = 0.0f;

   for (unsigned s = 0; s < D3D9_FF_STAGES; s++) {
      const float *m = dev->xform[XSLOT_TEX0 + s];

      for (unsigned j = 0; j < 4; j++)
         for (unsigned r = 0; r < 4; r++)
            c[D3D9_FF_VS_C_TEXM + 4 * s + j][r] = m[r * 4 + j];
   }

   for (unsigned i = 0, n = 0; i < D3D9_FF_LIGHTS && n < k->num_lights; i++) {
      if (dev->light[i].enabled && dev->light[i].defined)
         upload_light(dev, &dev->light[i].data, &c[D3D9_FF_VS_C_LIGHT + 8 * n++]);
   }
   dev->constants_dirty[0] = true;
}

static void
upload_ps_constants(struct d3d9_device *dev)
{
   float (*c)[4] = dev->constants[1];

   put_color(c[D3D9_FF_PS_C_TFACTOR], dev->rs[RS_TEXTUREFACTOR]);
   put_color(c[D3D9_FF_PS_C_FOGCOLOR], dev->rs[RS_FOGCOLOR]);
   fog_consts(dev, c[D3D9_FF_PS_C_FOG]);
   c[D3D9_FF_PS_C_CONSTS][0] = 0.0f;
   c[D3D9_FF_PS_C_CONSTS][1] = 1.0f;
   c[D3D9_FF_PS_C_CONSTS][2] = 0.5f;
   c[D3D9_FF_PS_C_CONSTS][3] = 0.0f;
   for (unsigned s = 0; s < D3D9_FF_STAGES; s++)
      put_color(c[D3D9_FF_PS_C_STAGE + s], dev->tss[s][TSS_CONSTANT]);
   c[D3D9_FF_PS_C_SCALE][0] = 2.0f;
   c[D3D9_FF_PS_C_SCALE][1] = 4.0f;
   c[D3D9_FF_PS_C_SCALE][2] = 0.0f;
   c[D3D9_FF_PS_C_SCALE][3] = 0.0f;
   for (unsigned s = 0; s < D3D9_FF_STAGES; s++) {
      const uint32_t *t = dev->tss[s];

      c[D3D9_FF_PS_C_BUMP + s][0] = bits_f(t[TSS_BUMPENVMAT00]);
      c[D3D9_FF_PS_C_BUMP + s][1] = bits_f(t[TSS_BUMPENVMAT01]);
      c[D3D9_FF_PS_C_BUMP + s][2] = bits_f(t[TSS_BUMPENVMAT10]);
      c[D3D9_FF_PS_C_BUMP + s][3] = bits_f(t[TSS_BUMPENVMAT11]);
      c[D3D9_FF_PS_C_BUMPL + s][0] = bits_f(t[TSS_BUMPENVLSCALE]);
      c[D3D9_FF_PS_C_BUMPL + s][1] = bits_f(t[TSS_BUMPENVLOFFSET]);
      c[D3D9_FF_PS_C_BUMPL + s][2] = 0.0f;
      c[D3D9_FF_PS_C_BUMPL + s][3] = 0.0f;
   }
   dev->constants_dirty[1] = true;
}

static bool
mat_inverse(const float *m, float *out)
{
   float a[4][8];

   for (unsigned r = 0; r < 4; r++)
      for (unsigned c = 0; c < 8; c++)
         a[r][c] = c < 4 ? m[r * 4 + c] : (c - 4 == r ? 1.0f : 0.0f);
   for (unsigned i = 0; i < 4; i++) {
      unsigned p = i;

      for (unsigned r = i + 1; r < 4; r++)
         if (fabsf(a[r][i]) > fabsf(a[p][i]))
            p = r;
      if (fabsf(a[p][i]) < 1e-12f)
         return false;
      if (p != i)
         for (unsigned c = 0; c < 8; c++) {
            float t = a[i][c];

            a[i][c] = a[p][c];
            a[p][c] = t;
         }
      float d = 1.0f / a[i][i];

      for (unsigned c = 0; c < 8; c++)
         a[i][c] *= d;
      for (unsigned r = 0; r < 4; r++) {
         float f = a[r][i];

         if (r == i)
            continue;
         for (unsigned c = 0; c < 8; c++)
            a[r][c] -= f * a[i][c];
      }
   }
   for (unsigned r = 0; r < 4; r++)
      for (unsigned c = 0; c < 4; c++)
         out[r * 4 + c] = a[r][c + 4];
   return true;
}

void
d3d9_ff_clip_upload(struct d3d9_device *dev, bool ff_vs)
{
   float (*c)[4] = dev->constants[0];
   float vp[16], inv[16];
   bool rhw = false, ok = false;

   if (ff_vs) {
      for (unsigned i = 0; dev->vdecl && i < dev->vdecl->count; i++)
         rhw |= dev->vdecl->el[i].usage == USAGE_POSITIONT;
      mat_mul(dev->xform[XSLOT_VIEW], dev->xform[XSLOT_PROJ], vp);
      ok = !rhw && mat_inverse(vp, inv);
   }
   for (unsigned i = 0; i < D3D9_CB_CLIP_COUNT; i++) {
      float *o = c[D3D9_CB_CLIP_BASE + i];

      if (!ff_vs) {
         memcpy(o, dev->clip_plane[i], sizeof(float) * 4);
      } else if (!ok) {
         o[0] = o[1] = o[2] = 0.0f;
         o[3] = 1.0f;
      } else {
         for (unsigned r = 0; r < 4; r++)
            o[r] = inv[r * 4 + 0] * dev->clip_plane[i][0] + inv[r * 4 + 1] * dev->clip_plane[i][1] +
                   inv[r * 4 + 2] * dev->clip_plane[i][2] + inv[r * 4 + 3] * dev->clip_plane[i][3];
      }
   }
   dev->constants_dirty[0] = true;
}

static struct d3d9_ff_entry *
find_entry(struct d3d9_device *dev, const struct d3d9_ff_key *k)
{
   for (unsigned i = 0; i < dev->ff_count; i++)
      if (!memcmp(&dev->ff_cache[i].key, k, sizeof(*k)))
         return &dev->ff_cache[i];
   if (dev->ff_count == dev->ff_cap) {
      unsigned cap = dev->ff_cap ? dev->ff_cap * 2 : 16;
      struct d3d9_ff_entry *n = realloc(dev->ff_cache, cap * sizeof(*n));

      if (!n)
         return NULL;
      dev->ff_cache = n;
      dev->ff_cap = cap;
   }
   memset(&dev->ff_cache[dev->ff_count], 0, sizeof(dev->ff_cache[0]));
   dev->ff_cache[dev->ff_count].key = *k;
   return &dev->ff_cache[dev->ff_count++];
}

bool
d3d9_ff_prepare(struct d3d9_device *dev, struct d3d9_shader **vs, struct d3d9_shader **ps)
{
   struct d3d9_ff_key k;
   struct d3d9_ff_entry *e;
   uint32_t code[D3D9_FF_MAX_TOKENS];
   size_t n;

   if (!dev->vdecl && !*vs)
      return false;
   build_key(dev, &k);
   if (!*vs) {
      e = find_entry(dev, &k);
      if (!e)
         return false;
      if (!e->vs) {
         n = d3d9_ff_gen_vs(&k, code);
         e->vs = d3d9_shader_create(dev, code, (UINT)(n * sizeof(uint32_t)), false);
         if (!e->vs)
            return false;
      }
      *vs = e->vs;
      upload_vs_constants(dev, &k);
   }
   if (!*ps) {
      e = find_entry(dev, &k);
      if (!e)
         return false;
      if (!e->ps) {
         n = d3d9_ff_gen_ps(&k, code);
         e->ps = d3d9_shader_create(dev, code, (UINT)(n * sizeof(uint32_t)), true);
         if (!e->ps)
            return false;
      }
      *ps = e->ps;
      upload_ps_constants(dev);
   }
   return true;
}
