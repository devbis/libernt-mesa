/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 Gallium device state shared by the backend translation units
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef D3D9_DEVICE_H
#define D3D9_DEVICE_H

#include <stdbool.h>

#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "d3d9_shader.h"
#include "d3d9_ff_gen.h"

#define D3D9_FF_XFORMS 11


struct d3d9_ff_entry;

struct d3d9_shader
{
   void *cso;
   void *clip_cso, *retired_cso;
   unsigned clip_mask;
   uint32_t *code;
   UINT code_size;
   bool is_ps;
   struct d3d9_shader_info info;
};

struct d3d9_resource
{
   struct pipe_resource *res;
   unsigned format;
   HANDLE sg;
   uint32_t alloc;
   bool present;
   unsigned levels, layers;
   bool is_buffer;
   struct pipe_transfer **xfer;
};

struct d3d9_vdecl
{
   unsigned count;
   struct {
      uint16_t stream, offset;
      uint8_t type, usage, usage_index;
   } el[16];
};

#define D3D9_MAX_STREAMS 16
#define D3D9_PS_SAMPLERS 16
#define D3D9_VS_SAMPLERS 4
#define D3D9_MAX_SAMPLERS (D3D9_PS_SAMPLERS + D3D9_VS_SAMPLERS)
#define D3D9_VS_SAMPLER_STAGE0 257
#define D3D9_RS_COUNT 256
#define D3D9_TSS_COUNT 33

struct d3d9_device
{
   D3DDDI_DEVICEFUNCS orig;
   HANDLE rt_device;
   const D3DDDI_DEVICECALLBACKS *callbacks;
   struct pipe_screen *screen;
   struct pipe_context *pipe;
   float constants[2][D3D9_CB_TOTAL][4];
   bool constants_dirty[2];
   struct d3d9_shader *shader[2];

   uint32_t rs[D3D9_RS_COUNT];
   uint32_t tss[D3D9_MAX_SAMPLERS][D3D9_TSS_COUNT];
   bool blend_dirty, dsa_dirty, rast_dirty, sampler_dirty, vp_dirty, fb_dirty, velems_dirty;
   void *blend_cso, *dsa_cso, *rast_cso, *velems_cso;
   void *sampler_cso[D3D9_MAX_SAMPLERS];
   struct pipe_sampler_view *views[D3D9_MAX_SAMPLERS];
   struct d3d9_resource *textures[D3D9_MAX_SAMPLERS];
   struct d3d9_vdecl *vdecl;
   struct {
      struct d3d9_resource *res;
      const void *user;
      unsigned offset, stride;
   } stream[D3D9_MAX_STREAMS];
   struct {
      struct d3d9_resource *res;
      const void *user;
      unsigned stride;
   } index;
   struct pipe_framebuffer_state fb;
   struct d3d9_resource *rt, *zs;
   unsigned vp_x, vp_y, vp_w, vp_h;
   float z_min, z_max;
   struct pipe_scissor_state scissor;
   uint32_t freq[D3D9_MAX_STREAMS];
   float xform[D3D9_FF_XFORMS][16];
   D3DDDIARG_SETMATERIAL material;
   struct {
      bool defined, enabled;
      D3DDDI_LIGHT data;
   } light[D3D9_FF_LIGHTS];
   struct d3d9_ff_entry *ff_cache;
   unsigned ff_count, ff_cap;
   float clip_plane[D3D9_CB_CLIP_COUNT][4];
   bool clip_ff;
};

void d3d9_state_init(struct d3d9_device *dev);
void d3d9_state_fini(struct d3d9_device *dev);
void d3d9_state_install(D3DDDI_DEVICEFUNCS *functions);
void d3d9_resource_install(D3DDDI_DEVICEFUNCS *functions);
void d3d9_query_install(D3DDDI_DEVICEFUNCS *functions);
void d3d9_ff_init(struct d3d9_device *dev);
void d3d9_ff_fini(struct d3d9_device *dev);
void d3d9_ff_install(D3DDDI_DEVICEFUNCS *functions);
void d3d9_ff_clip_upload(struct d3d9_device *dev, bool ff_vs);
void *d3d9_shader_cso(struct d3d9_device *dev, struct d3d9_shader *sh, unsigned clip_mask);
bool d3d9_ff_prepare(struct d3d9_device *dev, struct d3d9_shader **vs, struct d3d9_shader **ps);
struct d3d9_shader *d3d9_shader_create(struct d3d9_device *dev, const UINT *code, UINT size, bool is_ps);
void d3d9_shader_destroy(struct d3d9_device *dev, struct d3d9_shader *sh);
HRESULT APIENTRY d3d9_caps_get(CONST D3DDDIARG_GETCAPS *data);

#endif
