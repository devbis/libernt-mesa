/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 event and occlusion queries on pipe queries
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <stdlib.h>

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windows.h>
#include <d3dkmthk.h>
#include <d3dumddi.h>

#include "pipe/p_context.h"
#include "pipe/p_defines.h"
#include "pipe/p_state.h"
#include "softgpuum_backend.h"
#include "d3d9_device.h"

struct d3d9_query
{
   D3DDDIQUERYTYPE type;
   struct pipe_query *q;
   bool issued;
   bool cpu_time;
};

#define NS_PER_SEC 1000000000ull

static HRESULT APIENTRY
d3d9_create_query(HANDLE device, D3DDDIARG_CREATEQUERY *a)
{
   struct d3d9_device *dev = SoftGpuUmGetBackendContext(device);
   struct d3d9_query *q;
   unsigned type;

   if (!dev)
      return E_INVALIDARG;
   if (a->QueryType == D3DDDIQUERYTYPE_EVENT)
      type = PIPE_QUERY_GPU_FINISHED;
   else if (a->QueryType == D3DDDIQUERYTYPE_OCCLUSION)
      type = PIPE_QUERY_OCCLUSION_COUNTER;
   else if (a->QueryType == D3DDDIQUERYTYPE_TIMESTAMP)
      type = dev->screen->caps.query_timestamp ? PIPE_QUERY_TIMESTAMP : PIPE_QUERY_GPU_FINISHED;
   else if (a->QueryType == D3DDDIQUERYTYPE_TIMESTAMPDISJOINT || a->QueryType == D3DDDIQUERYTYPE_TIMESTAMPFREQ) {
      q = calloc(1, sizeof(*q));
      if (!q)
         return E_OUTOFMEMORY;
      q->type = a->QueryType;
      a->hQuery = q;
      return S_OK;
   } else
      return E_NOTIMPL;
   q = calloc(1, sizeof(*q));
   if (!q)
      return E_OUTOFMEMORY;
   q->type = a->QueryType;
   q->cpu_time = a->QueryType == D3DDDIQUERYTYPE_TIMESTAMP && type == PIPE_QUERY_GPU_FINISHED;
   q->q = dev->pipe->create_query(dev->pipe, type, 0);
   if (!q->q) {
      free(q);
      return E_OUTOFMEMORY;
   }
   a->hQuery = q;
   return S_OK;
}

static HRESULT APIENTRY
d3d9_destroy_query(HANDLE device, HANDLE handle)
{
   struct d3d9_device *dev = SoftGpuUmGetBackendContext(device);
   struct d3d9_query *q = handle;

   if (!dev || !q)
      return E_INVALIDARG;
   if (q->q)
      dev->pipe->destroy_query(dev->pipe, q->q);
   free(q);
   return S_OK;
}

static HRESULT APIENTRY
d3d9_issue_query(HANDLE device, CONST D3DDDIARG_ISSUEQUERY *a)
{
   struct d3d9_device *dev = SoftGpuUmGetBackendContext(device);
   struct d3d9_query *q = a->hQuery;

   if (!dev || !q)
      return E_INVALIDARG;
   if (!q->q) {
      q->issued = true;
      return S_OK;
   }
   if (a->Flags.Begin && q->type == D3DDDIQUERYTYPE_OCCLUSION)
      dev->pipe->begin_query(dev->pipe, q->q);
   if (a->Flags.End) {
      dev->pipe->end_query(dev->pipe, q->q);
      q->issued = true;
   }
   return S_OK;
}

static HRESULT APIENTRY
d3d9_get_query_data(HANDLE device, CONST D3DDDIARG_GETQUERYDATA *a)
{
   struct d3d9_device *dev = SoftGpuUmGetBackendContext(device);
   struct d3d9_query *q = a->hQuery;
   union pipe_query_result res;

   if (!dev || !q || !a->pData)
      return E_INVALIDARG;
   if (!q->issued)
      return S_FALSE;
   if (q->type == D3DDDIQUERYTYPE_TIMESTAMPDISJOINT) {
      *(BOOL *)a->pData = FALSE;
      return S_OK;
   }
   if (q->type == D3DDDIQUERYTYPE_TIMESTAMPFREQ) {
      LARGE_INTEGER f;

      QueryPerformanceFrequency(&f);
      *(UINT64 *)a->pData = dev->screen->caps.query_timestamp ? NS_PER_SEC : (UINT64)f.QuadPart;
      return S_OK;
   }
   if (!dev->pipe->get_query_result(dev->pipe, q->q, false, &res)) {
      dev->pipe->flush(dev->pipe, NULL, 0);
      return S_FALSE;
   }
   if (q->type == D3DDDIQUERYTYPE_EVENT) {
      *(BOOL *)a->pData = TRUE;
   } else if (q->type == D3DDDIQUERYTYPE_TIMESTAMP) {
      LARGE_INTEGER now;

      QueryPerformanceCounter(&now);
      *(UINT64 *)a->pData = q->cpu_time ? (UINT64)now.QuadPart : res.u64;
   }
   else
      *(DWORD *)a->pData = res.u64 > 0xffffffffu ? 0xffffffffu : (DWORD)res.u64;
   return S_OK;
}

void
d3d9_query_install(D3DDDI_DEVICEFUNCS *f)
{
   f->pfnCreateQuery = d3d9_create_query;
   f->pfnDestroyQuery = d3d9_destroy_query;
   f->pfnIssueQuery = d3d9_issue_query;
   f->pfnGetQueryData = d3d9_get_query_data;
}
