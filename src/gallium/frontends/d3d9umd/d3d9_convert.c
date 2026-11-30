/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 enum to Gallium enum conversion
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include "util/blend.h"
#include "d3d9_convert.h"

#define FOURCC(a, b, c, d) ((unsigned)(a) | ((unsigned)(b) << 8) | ((unsigned)(c) << 16) | ((unsigned)(d) << 24))

enum pipe_format
d3d9_convert_format(unsigned fmt)
{
   switch (fmt) {
   case 21: return PIPE_FORMAT_B8G8R8A8_UNORM;
   case 22: return PIPE_FORMAT_B8G8R8X8_UNORM;
   case 23: return PIPE_FORMAT_B5G6R5_UNORM;
   case 24: return PIPE_FORMAT_B5G5R5X1_UNORM;
   case 25: return PIPE_FORMAT_B5G5R5A1_UNORM;
   case 26: return PIPE_FORMAT_B4G4R4A4_UNORM;
   case 28: return PIPE_FORMAT_A8_UNORM;
   case 31: return PIPE_FORMAT_R10G10B10A2_UNORM;
   case 32: return PIPE_FORMAT_R8G8B8A8_UNORM;
   case 33: return PIPE_FORMAT_R8G8B8X8_UNORM;
   case 34: return PIPE_FORMAT_R16G16_UNORM;
   case 35: return PIPE_FORMAT_B10G10R10A2_UNORM;
   case 50: return PIPE_FORMAT_L8_UNORM;
   case 51: return PIPE_FORMAT_L8A8_UNORM;
   case 60: return PIPE_FORMAT_R8G8_SNORM;
   case 63: return PIPE_FORMAT_R8G8B8A8_SNORM;
   case 70: return PIPE_FORMAT_Z16_UNORM;
   case 71: return PIPE_FORMAT_Z32_UNORM;
   case 75: return PIPE_FORMAT_Z24_UNORM_S8_UINT;
   case 77: return PIPE_FORMAT_Z24X8_UNORM;
   case 80: return PIPE_FORMAT_Z16_UNORM;
   case 111: return PIPE_FORMAT_R16_FLOAT;
   case 112: return PIPE_FORMAT_R16G16_FLOAT;
   case 113: return PIPE_FORMAT_R16G16B16A16_FLOAT;
   case 114: return PIPE_FORMAT_R32_FLOAT;
   case 116: return PIPE_FORMAT_R32G32B32A32_FLOAT;
   case FOURCC('D', 'X', 'T', '1'): return PIPE_FORMAT_DXT1_RGBA;
   case FOURCC('D', 'X', 'T', '3'): return PIPE_FORMAT_DXT3_RGBA;
   case FOURCC('D', 'X', 'T', '5'): return PIPE_FORMAT_DXT5_RGBA;
   default: return PIPE_FORMAT_NONE;
   }
}

int
d3d9_convert_blend_factor(unsigned blend)
{
   switch (blend) {
   case 1: return PIPE_BLENDFACTOR_ZERO;
   case 2: return PIPE_BLENDFACTOR_ONE;
   case 3: return PIPE_BLENDFACTOR_SRC_COLOR;
   case 4: return PIPE_BLENDFACTOR_INV_SRC_COLOR;
   case 5: return PIPE_BLENDFACTOR_SRC_ALPHA;
   case 6: return PIPE_BLENDFACTOR_INV_SRC_ALPHA;
   case 7: return PIPE_BLENDFACTOR_DST_ALPHA;
   case 8: return PIPE_BLENDFACTOR_INV_DST_ALPHA;
   case 9: return PIPE_BLENDFACTOR_DST_COLOR;
   case 10: return PIPE_BLENDFACTOR_INV_DST_COLOR;
   case 11: return PIPE_BLENDFACTOR_SRC_ALPHA_SATURATE;
   case 14: return PIPE_BLENDFACTOR_CONST_COLOR;
   case 15: return PIPE_BLENDFACTOR_INV_CONST_COLOR;
   default: return -1;
   }
}

int
d3d9_convert_blend_op(unsigned op)
{
   switch (op) {
   case 1: return PIPE_BLEND_ADD;
   case 2: return PIPE_BLEND_SUBTRACT;
   case 3: return PIPE_BLEND_REVERSE_SUBTRACT;
   case 4: return PIPE_BLEND_MIN;
   case 5: return PIPE_BLEND_MAX;
   default: return -1;
   }
}

int
d3d9_convert_compare(unsigned cmp)
{
   if (cmp < 1 || cmp > 8)
      return -1;
   return PIPE_FUNC_NEVER + (int)(cmp - 1);
}

int
d3d9_convert_stencil_op(unsigned op)
{
   switch (op) {
   case 1: return PIPE_STENCIL_OP_KEEP;
   case 2: return PIPE_STENCIL_OP_ZERO;
   case 3: return PIPE_STENCIL_OP_REPLACE;
   case 4: return PIPE_STENCIL_OP_INCR;
   case 5: return PIPE_STENCIL_OP_DECR;
   case 6: return PIPE_STENCIL_OP_INVERT;
   case 7: return PIPE_STENCIL_OP_INCR_WRAP;
   case 8: return PIPE_STENCIL_OP_DECR_WRAP;
   default: return -1;
   }
}

bool
d3d9_convert_primitive(unsigned pt, unsigned n, enum mesa_prim *mode, unsigned *count)
{
   switch (pt) {
   case 1: *mode = MESA_PRIM_POINTS; *count = n; return true;
   case 2: *mode = MESA_PRIM_LINES; *count = n * 2; return true;
   case 3: *mode = MESA_PRIM_LINE_STRIP; *count = n + 1; return true;
   case 4: *mode = MESA_PRIM_TRIANGLES; *count = n * 3; return true;
   case 5: *mode = MESA_PRIM_TRIANGLE_STRIP; *count = n + 2; return true;
   case 6: *mode = MESA_PRIM_TRIANGLE_FAN; *count = n + 2; return true;
   default: return false;
   }
}
