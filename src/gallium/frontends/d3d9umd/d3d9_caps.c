/*
 * PROJECT:     LiberNT Mali user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 adapter caps, format operations and query counts
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <string.h>

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windows.h>
#include <d3dkmthk.h>
#include <d3dumddi.h>
#include <d3d9caps.h>

#include "softgpuum_backend.h"
#include "d3d9_device.h"

#define D3D9_NFMT ((unsigned)(sizeof(d3d9_formats) / sizeof(d3d9_formats[0])))
#ifdef D3D9UMD_LIMA
/* Utgard: no vertex texture fetch, volume textures are not exposed, no DXT and no 32-bit float textures. */
#define TEX (FORMATOP_TEXTURE | FORMATOP_CUBETEXTURE | FORMATOP_3DACCELERATION)
#else
#define TEX (FORMATOP_VERTEXTEXTURE | FORMATOP_TEXTURE | FORMATOP_CUBETEXTURE | FORMATOP_VOLUMETEXTURE | FORMATOP_3DACCELERATION)
#endif
#define RT (FORMATOP_OFFSCREEN_RENDERTARGET | FORMATOP_SAME_FORMAT_RENDERTARGET | FORMATOP_OFFSCREENPLAIN)
#define DISP (FORMATOP_DISPLAYMODE | FORMATOP_PIXELSIZE)
#define DS (FORMATOP_ZSTENCIL | FORMATOP_ZSTENCIL_WITH_ARBITRARY_COLOR_DEPTH)

static const FORMATOP d3d9_formats[] = {
   { D3DDDIFMT_X8R8G8B8, TEX | RT | DISP | FORMATOP_AUTOGENMIPMAP | FORMATOP_SRGBREAD | FORMATOP_SRGBWRITE, 1, 1, 32 },
   { D3DDDIFMT_A8R8G8B8, TEX | RT | DISP | FORMATOP_AUTOGENMIPMAP | FORMATOP_SRGBREAD | FORMATOP_SRGBWRITE, 1, 1, 32 },
   { D3DDDIFMT_R5G6B5, TEX | RT | DISP | FORMATOP_AUTOGENMIPMAP, 1, 1, 16 },
   { D3DDDIFMT_A1R5G5B5, TEX | FORMATOP_OFFSCREENPLAIN | FORMATOP_AUTOGENMIPMAP, 1, 1, 16 },
   { D3DDDIFMT_A4R4G4B4, TEX | FORMATOP_OFFSCREENPLAIN | FORMATOP_AUTOGENMIPMAP, 1, 1, 16 },
   { D3DDDIFMT_A8, TEX | FORMATOP_OFFSCREENPLAIN, 1, 1, 8 },
   { D3DDDIFMT_L8, TEX | FORMATOP_OFFSCREENPLAIN, 1, 1, 8 },
   { D3DDDIFMT_A8L8, TEX | FORMATOP_OFFSCREENPLAIN, 1, 1, 16 },
   { D3DDDIFMT_A8B8G8R8, TEX | RT | FORMATOP_AUTOGENMIPMAP, 1, 1, 32 },
   { D3DDDIFMT_A16B16G16R16F, TEX | RT | FORMATOP_NOFILTER, 1, 1, 64 },
#ifndef D3D9UMD_LIMA
   { D3DDDIFMT_A32B32G32R32F, TEX | RT | FORMATOP_NOFILTER, 1, 1, 128 },
   { D3DDDIFMT_R32F, TEX | RT | FORMATOP_NOFILTER, 1, 1, 32 },
   { D3DDDIFMT_DXT1, FORMATOP_TEXTURE | FORMATOP_CUBETEXTURE, 1, 1, 0 },
   { D3DDDIFMT_DXT3, FORMATOP_TEXTURE | FORMATOP_CUBETEXTURE, 1, 1, 0 },
   { D3DDDIFMT_DXT5, FORMATOP_TEXTURE | FORMATOP_CUBETEXTURE, 1, 1, 0 },
#endif
   { D3DDDIFMT_D16, DS, 1, 1, 0 },
   { D3DDDIFMT_D24S8, DS, 1, 1, 0 },
   { D3DDDIFMT_D24X8, DS, 1, 1, 0 },
};

#ifdef D3D9UMD_LIMA
/* Lima's query results are stubs, so only EVENT is reported. */
static const D3DDDIQUERYTYPE d3d9_queries[] = {
   D3DDDIQUERYTYPE_EVENT,
};
#else
static const D3DDDIQUERYTYPE d3d9_queries[] = {
   D3DDDIQUERYTYPE_EVENT,
   D3DDDIQUERYTYPE_OCCLUSION,
   D3DDDIQUERYTYPE_TIMESTAMP,
   D3DDDIQUERYTYPE_TIMESTAMPDISJOINT,
   D3DDDIQUERYTYPE_TIMESTAMPFREQ,
};
#endif
#define D3D9_NQUERY ((unsigned)(sizeof(d3d9_queries) / sizeof(d3d9_queries[0])))

static bool
d3d9_format_known(D3DDDIFORMAT fmt, bool rt)
{
   for (unsigned i = 0; i < D3D9_NFMT; i++)
      if (d3d9_formats[i].Format == fmt)
         return !rt || (d3d9_formats[i].Operations & FORMATOP_OFFSCREEN_RENDERTARGET);
   return false;
}

static void
d3d9_fill_caps(D3DCAPS9 *c)
{
   memset(c, 0, sizeof(*c));
   c->DeviceType = D3DDEVTYPE_HAL;
   c->Caps2 = D3DCAPS2_CANAUTOGENMIPMAP | D3DCAPS2_DYNAMICTEXTURES | D3DCAPS2_FULLSCREENGAMMA;
   c->Caps3 = D3DCAPS3_ALPHA_FULLSCREEN_FLIP_OR_DISCARD;
   c->PresentationIntervals = D3DPRESENT_INTERVAL_ONE | D3DPRESENT_INTERVAL_IMMEDIATE;
   c->DevCaps = D3DDEVCAPS_EXECUTESYSTEMMEMORY | D3DDEVCAPS_EXECUTEVIDEOMEMORY |
                D3DDEVCAPS_TLVERTEXSYSTEMMEMORY | D3DDEVCAPS_TLVERTEXVIDEOMEMORY |
                D3DDEVCAPS_TEXTURESYSTEMMEMORY | D3DDEVCAPS_TEXTUREVIDEOMEMORY |
                D3DDEVCAPS_DRAWPRIMTLVERTEX | D3DDEVCAPS_DRAWPRIMITIVES2 |
                D3DDEVCAPS_DRAWPRIMITIVES2EX | D3DDEVCAPS_HWRASTERIZATION |
                D3DDEVCAPS_PUREDEVICE;
   c->PrimitiveMiscCaps = D3DPMISCCAPS_MASKZ | D3DPMISCCAPS_CULLNONE | D3DPMISCCAPS_CULLCW |
                          D3DPMISCCAPS_CULLCCW | D3DPMISCCAPS_COLORWRITEENABLE |
                          D3DPMISCCAPS_BLENDOP | D3DPMISCCAPS_SEPARATEALPHABLEND |
                          D3DPMISCCAPS_INDEPENDENTWRITEMASKS;
   c->RasterCaps = D3DPRASTERCAPS_DEPTHBIAS | D3DPRASTERCAPS_SCISSORTEST |
                   D3DPRASTERCAPS_SLOPESCALEDEPTHBIAS | D3DPRASTERCAPS_ZTEST |
                   D3DPRASTERCAPS_ANISOTROPY | D3DPRASTERCAPS_MIPMAPLODBIAS;
   c->ZCmpCaps = D3DPCMPCAPS_NEVER | D3DPCMPCAPS_LESS | D3DPCMPCAPS_EQUAL | D3DPCMPCAPS_LESSEQUAL |
                 D3DPCMPCAPS_GREATER | D3DPCMPCAPS_NOTEQUAL | D3DPCMPCAPS_GREATEREQUAL | D3DPCMPCAPS_ALWAYS;
   c->AlphaCmpCaps = c->ZCmpCaps;
   c->SrcBlendCaps = D3DPBLENDCAPS_ZERO | D3DPBLENDCAPS_ONE | D3DPBLENDCAPS_SRCCOLOR |
                     D3DPBLENDCAPS_INVSRCCOLOR | D3DPBLENDCAPS_SRCALPHA | D3DPBLENDCAPS_INVSRCALPHA |
                     D3DPBLENDCAPS_DESTALPHA | D3DPBLENDCAPS_INVDESTALPHA | D3DPBLENDCAPS_DESTCOLOR |
                     D3DPBLENDCAPS_INVDESTCOLOR | D3DPBLENDCAPS_SRCALPHASAT | D3DPBLENDCAPS_BLENDFACTOR;
   c->DestBlendCaps = c->SrcBlendCaps;
   c->ShadeCaps = D3DPSHADECAPS_COLORGOURAUDRGB | D3DPSHADECAPS_SPECULARGOURAUDRGB |
                  D3DPSHADECAPS_ALPHAGOURAUDBLEND | D3DPSHADECAPS_FOGGOURAUD;
   c->TextureCaps = D3DPTEXTURECAPS_ALPHA | D3DPTEXTURECAPS_CUBEMAP | D3DPTEXTURECAPS_MIPCUBEMAP |
                    D3DPTEXTURECAPS_MIPMAP | D3DPTEXTURECAPS_MIPVOLUMEMAP | D3DPTEXTURECAPS_PERSPECTIVE |
                    D3DPTEXTURECAPS_PROJECTED | D3DPTEXTURECAPS_VOLUMEMAP;
   c->TextureFilterCaps = D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MINFLINEAR |
                          D3DPTFILTERCAPS_MINFANISOTROPIC | D3DPTFILTERCAPS_MIPFPOINT |
                          D3DPTFILTERCAPS_MIPFLINEAR | D3DPTFILTERCAPS_MAGFPOINT |
                          D3DPTFILTERCAPS_MAGFLINEAR | D3DPTFILTERCAPS_MAGFANISOTROPIC;
   c->CubeTextureFilterCaps = c->TextureFilterCaps;
   c->VolumeTextureFilterCaps = c->TextureFilterCaps & ~(D3DPTFILTERCAPS_MINFANISOTROPIC | D3DPTFILTERCAPS_MAGFANISOTROPIC);
   c->TextureAddressCaps = D3DPTADDRESSCAPS_WRAP | D3DPTADDRESSCAPS_MIRROR | D3DPTADDRESSCAPS_CLAMP |
                           D3DPTADDRESSCAPS_BORDER | D3DPTADDRESSCAPS_MIRRORONCE;
   c->VolumeTextureAddressCaps = c->TextureAddressCaps;
   c->StretchRectFilterCaps = D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MAGFPOINT |
                              D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MAGFLINEAR;
   c->MaxTextureWidth = 4096;
   c->MaxTextureHeight = 4096;
   c->MaxVolumeExtent = 256;
   c->MaxTextureRepeat = 8192;
   c->MaxAnisotropy = 16;
   c->MaxVertexW = 1e10f;
   c->GuardBandLeft = c->GuardBandTop = -8192.0f;
   c->GuardBandRight = c->GuardBandBottom = 8192.0f;
   c->StencilCaps = D3DSTENCILCAPS_KEEP | D3DSTENCILCAPS_ZERO | D3DSTENCILCAPS_REPLACE |
                    D3DSTENCILCAPS_INCRSAT | D3DSTENCILCAPS_DECRSAT | D3DSTENCILCAPS_INVERT |
                    D3DSTENCILCAPS_INCR | D3DSTENCILCAPS_DECR | D3DSTENCILCAPS_TWOSIDED;
   c->MaxTextureBlendStages = 8;
   c->MaxSimultaneousTextures = 8;
   c->MaxPointSize = 256.0f;
   c->MaxPrimitiveCount = 0x00ffffff;
   c->MaxVertexIndex = 0x00ffffff;
   c->MaxStreams = D3D9_MAX_STREAMS;
   c->MaxStreamStride = 255;
   c->VertexShaderVersion = D3DVS_VERSION(3, 0);
   c->MaxVertexShaderConst = 256;
   c->PixelShaderVersion = D3DPS_VERSION(3, 0);
   c->PixelShader1xMaxValue = 65504.0f;
   c->NumSimultaneousRTs = 1;
   c->DeclTypes = D3DDTCAPS_UBYTE4 | D3DDTCAPS_UBYTE4N | D3DDTCAPS_SHORT2N | D3DDTCAPS_SHORT4N |
                  D3DDTCAPS_USHORT2N | D3DDTCAPS_USHORT4N | D3DDTCAPS_FLOAT16_2 | D3DDTCAPS_FLOAT16_4;
   c->MaxVertexShader30InstructionSlots = 512;
   c->MaxPixelShader30InstructionSlots = 512;
   c->MaxVShaderInstructionsExecuted = 65535;
   c->MaxPShaderInstructionsExecuted = 65535;
   c->NumberOfAdaptersInGroup = 1;
#ifdef D3D9UMD_LIMA
   c->TextureCaps &= ~(D3DPTEXTURECAPS_MIPVOLUMEMAP | D3DPTEXTURECAPS_VOLUMEMAP);
   c->VolumeTextureFilterCaps = 0;
   c->VolumeTextureAddressCaps = 0;
   c->MaxVolumeExtent = 0;
   c->MaxPointSize = 100.0f;
   c->VertexShaderVersion = D3DVS_VERSION(2, 0);
   c->PixelShaderVersion = D3DPS_VERSION(2, 0);
   c->VS20Caps.NumTemps = D3DVS20_MIN_NUMTEMPS;
   c->VS20Caps.StaticFlowControlDepth = D3DVS20_MIN_STATICFLOWCONTROLDEPTH;
   c->PS20Caps.NumTemps = D3DPS20_MIN_NUMTEMPS;
   c->PS20Caps.NumInstructionSlots = D3DPS20_MIN_NUMINSTRUCTIONSLOTS;
   c->MaxVertexShader30InstructionSlots = 0;
   c->MaxPixelShader30InstructionSlots = 0;
   c->MaxVShaderInstructionsExecuted = 65535;
   c->MaxPShaderInstructionsExecuted = 0;
#endif
}

HRESULT APIENTRY
d3d9_caps_get(CONST D3DDDIARG_GETCAPS *data)
{
   switch (data->Type) {
   case D3DDDICAPS_GETD3D9CAPS:
      if (data->DataSize < sizeof(D3DCAPS9))
         return E_INVALIDARG;
      d3d9_fill_caps(data->pData);
      return S_OK;
   case D3DDDICAPS_GETFORMATCOUNT:
      if (data->DataSize < sizeof(UINT))
         return E_INVALIDARG;
      *(UINT *)data->pData = D3D9_NFMT;
      return S_OK;
   case D3DDDICAPS_GETFORMATDATA:
      if (data->DataSize < sizeof(d3d9_formats))
         return E_INVALIDARG;
      memset(data->pData, 0, data->DataSize);
      memcpy(data->pData, d3d9_formats, sizeof(d3d9_formats));
      return S_OK;
   case D3DDDICAPS_GETMULTISAMPLEQUALITYLEVELS: {
      DDIMULTISAMPLEQUALITYLEVELSDATA *q = data->pData;

      if (data->DataSize < sizeof(*q))
         return E_INVALIDARG;
      q->QualityLevels = (q->MsType == D3DDDIMULTISAMPLE_NONE || q->MsType == D3DDDIMULTISAMPLE_4_SAMPLES) &&
                         d3d9_format_known(q->Format, false) ? 1 : 0;
#ifdef D3D9UMD_LIMA
      if (q->MsType != D3DDDIMULTISAMPLE_NONE && q->Format == D3DDDIFMT_A16B16G16R16F)
         q->QualityLevels = 0;
#endif
      return S_OK;
   }
   case D3DDDICAPS_GETD3DQUERYCOUNT:
      if (data->DataSize < sizeof(UINT))
         return E_INVALIDARG;
      *(UINT *)data->pData = D3D9_NQUERY;
      return S_OK;
   case D3DDDICAPS_GETD3DQUERYDATA:
      if (data->DataSize < sizeof(d3d9_queries))
         return E_INVALIDARG;
      memcpy(data->pData, d3d9_queries, sizeof(d3d9_queries));
      return S_OK;
   default:
      return E_NOTIMPL;
   }
}
