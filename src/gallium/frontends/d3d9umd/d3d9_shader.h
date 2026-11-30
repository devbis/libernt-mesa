/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 shader model 1.x-3.0 to TGSI translation
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef D3D9_SHADER_H
#define D3D9_SHADER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pipe/p_shader_tokens.h"

/* Constant buffer 0 layout in vec4 units. */
#define D3D9_CB_FLOAT_BASE 0
#define D3D9_CB_FLOAT_COUNT 256
#define D3D9_CB_INT_BASE 256
#define D3D9_CB_INT_COUNT 16
#define D3D9_CB_BOOL_BASE 272
#define D3D9_CB_BOOL_COUNT 16
#define D3D9_CB_CLIP_BASE 288
#define D3D9_CB_CLIP_COUNT 6
#define D3D9_CB_TOTAL 294

#define D3D9_SHADER_MAX_INPUTS 16
#define D3D9_SHADER_MAX_SAMPLERS 17

/* Generic semantic indices used to link vertex outputs to pixel inputs. */
#define D3D9_GENERIC_TEXCOORD 0
#define D3D9_GENERIC_FOG 16
#define D3D9_GENERIC_CLIP 24

struct d3d9_shader_input
{
   uint8_t reg;
   uint8_t usage;
   uint8_t index;
};

struct d3d9_shader_info
{
   uint32_t type;
   uint32_t major;
   uint32_t minor;
   unsigned num_inputs;
   struct d3d9_shader_input inputs[D3D9_SHADER_MAX_INPUTS];
   uint16_t sampler_mask;
   uint8_t sampler_type[D3D9_SHADER_MAX_SAMPLERS];
   bool writes_depth;
   bool uses_kill;
};

/* Returns the TGSI token array to be freed by the caller with ureg_free_tokens(), or NULL. */
struct tgsi_token *d3d9_shader_translate(const uint32_t *code, size_t count, struct d3d9_shader_info *info,
                                         unsigned clip_mask);

#endif
