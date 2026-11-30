/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 Gallium backend for the softgpuum UMD core, backed by Panfrost
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <stdlib.h>

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windows.h>
#include <d3dkmthk.h>
#include <d3dumddi.h>

#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "panfrost_d3dkmt_public.h"
#include "softgpuum_backend.h"
#include "d3d9_device.h"
#include "d3d9_shaders.h"

static HRESULT APIENTRY
d3d9_create_device(HANDLE device, D3DDDI_DEVICEFUNCS *functions, VOID **context)
{
   struct d3d9_device *dev;
   HANDLE rt_adapter, rt_device;
   const D3DDDI_DEVICECALLBACKS *callbacks;
   HRESULT hr;

   hr = SoftGpuUmGetRuntime(device, &rt_adapter, &rt_device, &callbacks);
   if (FAILED(hr))
      return hr;
   dev = calloc(1, sizeof(*dev));
   if (!dev)
      return E_OUTOFMEMORY;
   dev->screen = panfrost_d3dkmt_screen_create_umd(rt_adapter, rt_device, callbacks);
   if (!dev->screen) {
      free(dev);
      return E_FAIL;
   }
   dev->pipe = dev->screen->context_create(dev->screen, NULL, 0);
   if (!dev->pipe) {
      dev->screen->destroy(dev->screen);
      free(dev);
      return E_FAIL;
   }
   dev->orig = *functions;
   dev->rt_device = rt_device;
   dev->callbacks = callbacks;
   d3d9_state_init(dev);
   d3d9_ff_init(dev);
   d3d9_shaders_install(functions);
   d3d9_state_install(functions);
   d3d9_resource_install(functions);
   d3d9_ff_install(functions);
   d3d9_query_install(functions);
   /* TODO: instancing, lighting and fog. */
   *context = dev;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_can_destroy_device(HANDLE device, VOID *context)
{
   (void)device;
   (void)context;
   return S_OK;
}

static VOID APIENTRY
d3d9_destroy_device(HANDLE device, VOID *context)
{
   struct d3d9_device *dev = context;

   (void)device;
   if (!dev)
      return;
   d3d9_ff_fini(dev);
   d3d9_state_fini(dev);
   dev->pipe->flush(dev->pipe, NULL, 0);
   dev->pipe->destroy(dev->pipe);
   dev->screen->destroy(dev->screen);
   free(dev);
}

static CONST SOFTGPUUM_BACKEND d3d9_backend = {
   .GetCaps = d3d9_caps_get,
   .CreateDevice = d3d9_create_device,
   .CanDestroyDevice = d3d9_can_destroy_device,
   .DestroyDevice = d3d9_destroy_device,
};

CONST SOFTGPUUM_BACKEND *APIENTRY
SoftGpuUmGetBackend(VOID)
{
   return &d3d9_backend;
}
