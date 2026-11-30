/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Fixed-function Direct3D 9 shader bytecode generator
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef D3D9_FF_GEN_H
#define D3D9_FF_GEN_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define D3D9_FF_MAX_TOKENS 4096
#define D3D9_FF_STAGES 8
#define D3D9_FF_LIGHTS 8

#define D3D9_FF_STAGE_OFF 0
#define D3D9_FF_STAGE_SKIP 0xFE

enum d3d9_ff_fog
{
   D3D9_FF_FOG_NONE,
   D3D9_FF_FOG_EXP,
   D3D9_FF_FOG_EXP2,
   D3D9_FF_FOG_LINEAR
};

struct d3d9_ff_stage
{
   uint8_t colorop, alphaop;
   uint8_t colorarg[3], alphaarg[3];
   uint8_t result_temp;
   uint8_t sampler;
   uint8_t texcoord_index;
   uint8_t gen;
   uint8_t xform_count;
   uint8_t projected;
};

struct d3d9_ff_key
{
   uint8_t rhw, has_normal, has_color0, has_color1;
   uint8_t tc_mask;
   uint8_t lighting, normalize, local_viewer, specular_enable, specular_used;
   uint8_t mat_src[4];
   uint8_t num_lights;
   uint8_t light_type[D3D9_FF_LIGHTS];
   uint8_t fog_vertex, fog_table, range_fog;
   struct d3d9_ff_stage stage[D3D9_FF_STAGES];
};

/*
 * VS constants: c0-3 WVP columns, c4 (2/w, -2/h, -1, 1), c6 ones, c7 zeros, c8-10 WV columns,
 * c12-14 rows of the inverse WV 3x3, c15 fog, c17 global ambient, c18-21 material amb/dif/spe/emi,
 * c22 (power, -2, 0, 0), c23 (0, 0, 1, 0), c24+4*s texture matrix columns, c64+8*i light i
 * (position or direction to light, diffuse, specular, ambient, attenuation + range, spot params, spot direction).
 * PS constants: c0 texture factor, c1 fog colour, c2 fog, c3 (0, 1, 0.5, 0), c4+s stage constant, c13 (2, 4, 0, 0).
 * Fog constants are (a, b, exp, exp2) so linear = sat(a + b*d), exp = 2^(exp*d), exp2 = 2^(exp2*d*d).
 */
#define D3D9_FF_VS_C_WVP 0
#define D3D9_FF_VS_C_VP 4
#define D3D9_FF_VS_C_ONES 6
#define D3D9_FF_VS_C_ZEROS 7
#define D3D9_FF_VS_C_WV 8
#define D3D9_FF_VS_C_NM 12
#define D3D9_FF_VS_C_FOG 15
#define D3D9_FF_VS_C_GAMB 17
#define D3D9_FF_VS_C_MAT 18
#define D3D9_FF_VS_C_MISC 22
#define D3D9_FF_VS_C_Z1 23
#define D3D9_FF_VS_C_TEXM 24
#define D3D9_FF_VS_C_LIGHT 64

#define D3D9_FF_PS_C_TFACTOR 0
#define D3D9_FF_PS_C_FOGCOLOR 1
#define D3D9_FF_PS_C_FOG 2
#define D3D9_FF_PS_C_CONSTS 3
#define D3D9_FF_PS_C_STAGE 4
#define D3D9_FF_PS_C_SCALE 13
#define D3D9_FF_PS_C_BUMP 16
#define D3D9_FF_PS_C_BUMPL 24

size_t d3d9_ff_gen_vs(const struct d3d9_ff_key *key, uint32_t *out);
size_t d3d9_ff_gen_ps(const struct d3d9_ff_key *key, uint32_t *out);

#endif
