/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 shader objects and shader constants over Gallium
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windows.h>
#include <d3dkmthk.h>
#include <d3dumddi.h>

#include "pipe/p_state.h"
#include "tgsi/tgsi_ureg.h"
#include "softgpuum_backend.h"
#include "d3d9_sm.h"
#include "d3d9_device.h"
#include "d3d9_shaders.h"

#define STAGE_VS 0
#define STAGE_PS 1

static const mesa_shader_stage stage_map[2] = {MESA_SHADER_VERTEX, MESA_SHADER_FRAGMENT};

static struct d3d9_shader *
shader_create(struct d3d9_device *dev, const UINT *code, UINT size, bool is_ps)
{
   struct d3d9_shader *sh;
   struct tgsi_token *tokens;
   struct pipe_shader_state state;

   if (!code || size < sizeof(UINT) * 2)
      return NULL;
   sh = calloc(1, sizeof(*sh));
   if (!sh)
      return NULL;
   tokens = d3d9_shader_translate(code, size / sizeof(UINT), &sh->info, 0);
   if (!tokens) {
      free(sh);
      return NULL;
   }
   if ((sh->info.type == D3D9_SM_PIXEL) != is_ps) {
      ureg_free_tokens(tokens);
      free(sh);
      return NULL;
   }
   memset(&state, 0, sizeof(state));
   state.tokens = tokens;
   sh->is_ps = is_ps;
   sh->cso = is_ps ? dev->pipe->create_fs_state(dev->pipe, &state) : dev->pipe->create_vs_state(dev->pipe, &state);
   ureg_free_tokens(tokens);
   sh->code = malloc(size);
   if (!sh->code || !sh->cso) {
      if (sh->cso) {
         if (is_ps)
            dev->pipe->delete_fs_state(dev->pipe, sh->cso);
         else
            dev->pipe->delete_vs_state(dev->pipe, sh->cso);
      }
      free(sh->code);
      free(sh);
      return NULL;
   }
   memcpy(sh->code, code, size);
   sh->code_size = size;
   return sh;
}

static void
delete_cso(struct d3d9_device *dev, bool is_ps, void *cso)
{
   if (!cso)
      return;
   if (is_ps)
      dev->pipe->delete_fs_state(dev->pipe, cso);
   else
      dev->pipe->delete_vs_state(dev->pipe, cso);
}

void *
d3d9_shader_cso(struct d3d9_device *dev, struct d3d9_shader *sh, unsigned clip_mask)
{
   struct d3d9_shader_info info;
   struct pipe_shader_state state;
   struct tgsi_token *tokens;

   if (!clip_mask)
      return sh->cso;
   if (sh->clip_mask == clip_mask)
      return sh->clip_cso ? sh->clip_cso : sh->cso;
   tokens = d3d9_shader_translate(sh->code, sh->code_size / sizeof(UINT), &info, clip_mask);
   if (!tokens) {
      sh->clip_mask = clip_mask;
      return sh->cso;
   }
   memset(&state, 0, sizeof(state));
   state.tokens = tokens;
   delete_cso(dev, sh->is_ps, sh->retired_cso);
   sh->retired_cso = sh->clip_cso;
   sh->clip_cso = sh->is_ps ? dev->pipe->create_fs_state(dev->pipe, &state) : dev->pipe->create_vs_state(dev->pipe, &state);
   ureg_free_tokens(tokens);
   sh->clip_mask = clip_mask;
   return sh->clip_cso ? sh->clip_cso : sh->cso;
}

struct d3d9_shader *
d3d9_shader_create(struct d3d9_device *dev, const UINT *code, UINT size, bool is_ps)
{
   return shader_create(dev, code, size, is_ps);
}

static void
shader_destroy(struct d3d9_device *dev, struct d3d9_shader *sh)
{
   unsigned stage = sh->is_ps ? STAGE_PS : STAGE_VS;

   if (dev->shader[stage] == sh) {
      dev->shader[stage] = NULL;
      if (sh->is_ps)
         dev->pipe->bind_fs_state(dev->pipe, NULL);
      else
         dev->pipe->bind_vs_state(dev->pipe, NULL);
   }
   if (sh->clip_cso || sh->retired_cso) {
      if (sh->is_ps)
         dev->pipe->bind_fs_state(dev->pipe, NULL);
      else
         dev->pipe->bind_vs_state(dev->pipe, NULL);
   }
   delete_cso(dev, sh->is_ps, sh->clip_cso);
   delete_cso(dev, sh->is_ps, sh->retired_cso);
   delete_cso(dev, sh->is_ps, sh->cso);
   free(sh->code);
   free(sh);
}

void
d3d9_shader_destroy(struct d3d9_device *dev, struct d3d9_shader *sh)
{
   shader_destroy(dev, sh);
}

static HRESULT
shader_set(struct d3d9_device *dev, HANDLE handle, bool is_ps)
{
   struct d3d9_shader *sh = handle;
   unsigned stage = is_ps ? STAGE_PS : STAGE_VS;

   if (sh && sh->is_ps != is_ps)
      return E_INVALIDARG;
   dev->shader[stage] = sh;
   if (is_ps)
      dev->pipe->bind_fs_state(dev->pipe, sh ? sh->cso : NULL);
   else
      dev->pipe->bind_vs_state(dev->pipe, sh ? sh->cso : NULL);
   dev->constants_dirty[stage] = true;
   return S_OK;
}

static HRESULT
const_set(struct d3d9_device *dev, unsigned stage, unsigned base, unsigned limit, UINT reg, UINT count, const void *data,
          unsigned stride_floats, bool is_bool)
{
   float *dst;
   unsigned i;

   if (reg >= limit || count > limit - reg)
      return E_INVALIDARG;
   dst = &dev->constants[stage][base + reg][0];
   if (is_bool) {
      const BOOL *src = data;

      for (i = 0; i < count; i++) {
         dst[i * 4 + 0] = src[i] ? 1.0f : 0.0f;
         dst[i * 4 + 1] = dst[i * 4 + 2] = dst[i * 4 + 3] = dst[i * 4 + 0];
      }
   } else {
      memcpy(dst, data, (size_t)count * stride_floats * sizeof(float));
   }
   dev->constants_dirty[stage] = true;
   return S_OK;
}

#define DEV(h) ((struct d3d9_device *)SoftGpuUmGetBackendContext(h))

static HRESULT APIENTRY
d3d9_create_pixel_shader(HANDLE device, D3DDDIARG_CREATEPIXELSHADER *args, const UINT *code)
{
   struct d3d9_shader *sh = shader_create(DEV(device), code, args->CodeSize, true);

   if (!sh)
      return E_FAIL;
   args->ShaderHandle = sh;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_create_vertex_shader_func(HANDLE device, D3DDDIARG_CREATEVERTEXSHADERFUNC *args, const UINT *code)
{
   struct d3d9_shader *sh = shader_create(DEV(device), code, args->Size, false);

   if (!sh)
      return E_FAIL;
   args->ShaderHandle = sh;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_delete_shader(HANDLE device, HANDLE shader)
{
   if (shader)
      shader_destroy(DEV(device), shader);
   return S_OK;
}

static HRESULT APIENTRY
d3d9_set_pixel_shader(HANDLE device, HANDLE shader)
{
   return shader_set(DEV(device), shader, true);
}

static HRESULT APIENTRY
d3d9_set_vertex_shader_func(HANDLE device, HANDLE shader)
{
   return shader_set(DEV(device), shader, false);
}

static HRESULT APIENTRY
d3d9_set_pixel_shader_const(HANDLE device, CONST D3DDDIARG_SETPIXELSHADERCONST *a, CONST FLOAT *data)
{
   return const_set(DEV(device), STAGE_PS, D3D9_CB_FLOAT_BASE, D3D9_CB_FLOAT_COUNT, a->Register, a->Count, data, 4, false);
}

static HRESULT APIENTRY
d3d9_set_pixel_shader_const_i(HANDLE device, CONST D3DDDIARG_SETPIXELSHADERCONSTI *a, CONST INT *data)
{
   return const_set(DEV(device), STAGE_PS, D3D9_CB_INT_BASE, D3D9_CB_INT_COUNT, a->Register, a->Count, data, 4, false);
}

static HRESULT APIENTRY
d3d9_set_pixel_shader_const_b(HANDLE device, CONST D3DDDIARG_SETPIXELSHADERCONSTB *a, CONST BOOL *data)
{
   return const_set(DEV(device), STAGE_PS, D3D9_CB_BOOL_BASE, D3D9_CB_BOOL_COUNT, a->Register, a->Count, data, 1, true);
}

static HRESULT APIENTRY
d3d9_set_vertex_shader_const(HANDLE device, CONST D3DDDIARG_SETVERTEXSHADERCONST *a, CONST VOID *data)
{
   return const_set(DEV(device), STAGE_VS, D3D9_CB_FLOAT_BASE, D3D9_CB_FLOAT_COUNT, a->Register, a->Count, data, 4, false);
}

static HRESULT APIENTRY
d3d9_set_vertex_shader_const_i(HANDLE device, CONST D3DDDIARG_SETVERTEXSHADERCONSTI *a, CONST INT *data)
{
   return const_set(DEV(device), STAGE_VS, D3D9_CB_INT_BASE, D3D9_CB_INT_COUNT, a->Register, a->Count, data, 4, false);
}

static HRESULT APIENTRY
d3d9_set_vertex_shader_const_b(HANDLE device, CONST D3DDDIARG_SETVERTEXSHADERCONSTB *a, CONST BOOL *data)
{
   return const_set(DEV(device), STAGE_VS, D3D9_CB_BOOL_BASE, D3D9_CB_BOOL_COUNT, a->Register, a->Count, data, 1, true);
}

void
d3d9_shaders_install(D3DDDI_DEVICEFUNCS *f)
{
   f->pfnCreatePixelShader = d3d9_create_pixel_shader;
   f->pfnDeletePixelShader = d3d9_delete_shader;
   f->pfnSetPixelShader = d3d9_set_pixel_shader;
   f->pfnSetPixelShaderConst = d3d9_set_pixel_shader_const;
   f->pfnSetPixelShaderConstI = d3d9_set_pixel_shader_const_i;
   f->pfnSetPixelShaderConstB = d3d9_set_pixel_shader_const_b;
   f->pfnCreateVertexShaderFunc = d3d9_create_vertex_shader_func;
   f->pfnDeleteVertexShaderFunc = d3d9_delete_shader;
   f->pfnSetVertexShaderFunc = d3d9_set_vertex_shader_func;
   f->pfnSetVertexShaderConst = d3d9_set_vertex_shader_const;
   f->pfnSetVertexShaderConstI = d3d9_set_vertex_shader_const_i;
   f->pfnSetVertexShaderConstB = d3d9_set_vertex_shader_const_b;
}

void
d3d9_shaders_flush_constants(struct d3d9_device *dev)
{
   unsigned stage;

   for (stage = 0; stage < 2; stage++) {
      struct pipe_constant_buffer cb;

      if (!dev->constants_dirty[stage])
         continue;
      memset(&cb, 0, sizeof(cb));
      cb.user_buffer = dev->constants[stage];
      cb.buffer_size = sizeof(dev->constants[stage]);
      dev->pipe->set_constant_buffer(dev->pipe, stage_map[stage], 0, &cb);
      dev->constants_dirty[stage] = false;
   }
}
