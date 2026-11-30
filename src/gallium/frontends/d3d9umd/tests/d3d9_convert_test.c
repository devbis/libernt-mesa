/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Host test for Direct3D 9 enum conversion
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <stdio.h>

#include "../d3d9_convert.h"

static int failures;

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

int main(void)
{
   enum mesa_prim mode;
   unsigned n;

   CHECK(d3d9_convert_format(21) == PIPE_FORMAT_B8G8R8A8_UNORM);
   CHECK(d3d9_convert_format(75) == PIPE_FORMAT_Z24_UNORM_S8_UINT);
   CHECK(d3d9_convert_format(0x31545844) == PIPE_FORMAT_DXT1_RGBA);
   CHECK(d3d9_convert_format(9999) == PIPE_FORMAT_NONE);
   CHECK(d3d9_convert_blend_factor(1) == PIPE_BLENDFACTOR_ZERO);
   CHECK(d3d9_convert_blend_factor(15) == PIPE_BLENDFACTOR_INV_CONST_COLOR);
   CHECK(d3d9_convert_blend_factor(12) == -1);
   CHECK(d3d9_convert_blend_op(3) == PIPE_BLEND_REVERSE_SUBTRACT);
   CHECK(d3d9_convert_blend_op(0) == -1);
   CHECK(d3d9_convert_compare(1) == PIPE_FUNC_NEVER);
   CHECK(d3d9_convert_compare(4) == PIPE_FUNC_LEQUAL);
   CHECK(d3d9_convert_compare(8) == PIPE_FUNC_ALWAYS);
   CHECK(d3d9_convert_compare(9) == -1);
   CHECK(d3d9_convert_stencil_op(4) == PIPE_STENCIL_OP_INCR);
   CHECK(d3d9_convert_stencil_op(7) == PIPE_STENCIL_OP_INCR_WRAP);
   CHECK(d3d9_convert_primitive(5, 10, &mode, &n) && mode == MESA_PRIM_TRIANGLE_STRIP && n == 12);
   CHECK(d3d9_convert_primitive(4, 2, &mode, &n) && mode == MESA_PRIM_TRIANGLES && n == 6);
   CHECK(d3d9_convert_primitive(3, 3, &mode, &n) && n == 4);
   CHECK(!d3d9_convert_primitive(7, 1, &mode, &n));
   printf(failures ? "FAILED\n" : "OK\n");
   return failures != 0;
}
