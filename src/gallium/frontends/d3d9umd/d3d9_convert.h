/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 enum to Gallium enum conversion
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef D3D9_CONVERT_H
#define D3D9_CONVERT_H

#include <stdbool.h>

#include "pipe/p_defines.h"
#include "util/format/u_formats.h"
#include "compiler/shader_enums.h"

/* Conversions return -1 (or PIPE_FORMAT_NONE) for values D3D9 does not define. */
enum pipe_format d3d9_convert_format(unsigned d3dfmt);
int d3d9_convert_blend_factor(unsigned d3dblend);
int d3d9_convert_blend_op(unsigned d3dop);
int d3d9_convert_compare(unsigned d3dcmp);
int d3d9_convert_stencil_op(unsigned d3dop);

/* Returns false for an invalid primitive type; the vertex count is derived from the primitive count. */
bool d3d9_convert_primitive(unsigned d3dpt, unsigned prim_count, enum mesa_prim *mode, unsigned *vertex_count);

#endif
