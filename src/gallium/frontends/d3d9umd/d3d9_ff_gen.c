/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Fixed-function Direct3D 9 shader bytecode generator
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <stdarg.h>

#include "d3d9_ff_gen.h"

enum { OP_MOV = 1, OP_ADD = 2, OP_SUB = 3, OP_MAD = 4, OP_MUL = 5, OP_RCP = 6, OP_RSQ = 7, OP_DP3 = 8,
       OP_DP4 = 9, OP_MAX = 11, OP_SLT = 12, OP_EXP = 14, OP_LRP = 18, OP_DCL = 31, OP_POW = 32,
       OP_ABS = 35, OP_NRM = 36, OP_TEXLD = 66 };

enum { R_TEMP = 0, R_IN = 1, R_CONST = 2, R_OUT = 6, R_COLOROUT = 8, R_SAMPLER = 10 };

#define SW(x, y, z, w) ((x) | ((y) << 2) | ((z) << 4) | ((w) << 6))
#define XYZW 0xE4u
#define XXXX 0x00u
#define YYYY 0x55u
#define ZZZZ 0xAAu
#define WWWW 0xFFu

#define USAGE_POSITION 0u
#define USAGE_NORMAL 3u
#define USAGE_TEXCOORD 5u
#define USAGE_POSITIONT 9u
#define USAGE_COLOR 10u
#define USAGE_FOG 11u

#define SMP_2D 2u
#define SMP_CUBE 3u
#define SMP_VOLUME 4u

#define SAT(d) ((d) | (1u << 20))
#define NEG(s) ((s) | (1u << 24))

#define TA_DIFFUSE 0u
#define TA_CURRENT 1u
#define TA_TEXTURE 2u
#define TA_TFACTOR 3u
#define TA_SPECULAR 4u
#define TA_TEMP 5u
#define TA_CONSTANT 6u
#define TA_COMPLEMENT 0x10u

#define LIGHT_POINT 1
#define LIGHT_SPOT 2
#define LIGHT_DIRECTIONAL 3

struct emit
{
   uint32_t *out;
   size_t n;
};

static uint32_t
regbits(unsigned type, unsigned num)
{
   return 0x80000000u | ((type & 7u) << 28) | ((type >> 3) << 11) | num;
}

static uint32_t
D(unsigned type, unsigned num, unsigned mask)
{
   return regbits(type, num) | (mask << 16);
}

static uint32_t
S(unsigned type, unsigned num, unsigned swz)
{
   return regbits(type, num) | (swz << 16);
}

static void
put(struct emit *e, uint32_t v)
{
   e->out[e->n++] = v;
}

static void
ins(struct emit *e, unsigned op, unsigned ctrl, unsigned n, ...)
{
   va_list ap;

   put(e, op | (ctrl << 16) | (n << 24));
   va_start(ap, n);
   while (n--)
      put(e, va_arg(ap, uint32_t));
   va_end(ap);
}

static void
dcl(struct emit *e, uint32_t usage, uint32_t index, uint32_t dst)
{
   put(e, OP_DCL | (2u << 24));
   put(e, 0x80000000u | usage | (index << 16));
   put(e, dst);
}

static void
dcl_sampler(struct emit *e, unsigned num, unsigned type)
{
   put(e, OP_DCL | (2u << 24));
   put(e, 0x80000000u | (type << 27));
   put(e, D(R_SAMPLER, num, 0xF));
}

static bool
stage_active(const struct d3d9_ff_stage *st)
{
   return st->colorop != D3D9_FF_STAGE_OFF && st->colorop != D3D9_FF_STAGE_SKIP && st->sampler;
}

static void
emit_fog(struct emit *e, unsigned mode, uint32_t d, unsigned t, unsigned creg)
{
   switch (mode) {
   case D3D9_FF_FOG_LINEAR:
      ins(e, OP_MAD, 0, 4, SAT(D(R_TEMP, t, 0xF)), d, S(R_CONST, creg, YYYY), S(R_CONST, creg, XXXX));
      break;
   case D3D9_FF_FOG_EXP:
      ins(e, OP_MUL, 0, 3, D(R_TEMP, t, 0xF), d, S(R_CONST, creg, ZZZZ));
      ins(e, OP_EXP, 0, 2, D(R_TEMP, t, 0xF), S(R_TEMP, t, XXXX));
      break;
   default:
      ins(e, OP_MUL, 0, 3, D(R_TEMP, t, 0xF), d, d);
      ins(e, OP_MUL, 0, 3, D(R_TEMP, t, 0xF), S(R_TEMP, t, XYZW), S(R_CONST, creg, WWWW));
      ins(e, OP_EXP, 0, 2, D(R_TEMP, t, 0xF), S(R_TEMP, t, XXXX));
      break;
   }
}

static bool
vs_needs_view(const struct d3d9_ff_key *k)
{
   if (k->rhw)
      return false;
   if (k->lighting || k->fog_vertex || k->fog_table)
      return true;
   for (unsigned s = 0; s < D3D9_FF_STAGES; s++)
      if (stage_active(&k->stage[s]) && k->stage[s].gen >= 1 && k->stage[s].gen <= 4)
         return true;
   return false;
}

static bool
vs_needs_normal(const struct d3d9_ff_key *k)
{
   if (k->rhw)
      return false;
   if (k->lighting)
      return true;
   for (unsigned s = 0; s < D3D9_FF_STAGES; s++)
      if (stage_active(&k->stage[s]) && (k->stage[s].gen == 1 || k->stage[s].gen >= 3))
         return true;
   return false;
}

static uint32_t
vs_mat(const struct d3d9_ff_key *k, unsigned which)
{
   unsigned src = k->mat_src[which];

   if (src == 1)
      return k->has_color0 ? S(R_IN, 2, XYZW) : S(R_CONST, D3D9_FF_VS_C_ONES, XYZW);
   if (src == 2)
      return k->has_color1 ? S(R_IN, 3, XYZW) : S(R_CONST, D3D9_FF_VS_C_ZEROS, XYZW);
   return S(R_CONST, D3D9_FF_VS_C_MAT + which, XYZW);
}

static void
vs_light(struct emit *e, const struct d3d9_ff_key *k, unsigned i)
{
   unsigned base = D3D9_FF_VS_C_LIGHT + 8 * i;
   unsigned type = k->light_type[i];

   if (type == LIGHT_DIRECTIONAL) {
      ins(e, OP_MOV, 0, 2, D(R_TEMP, 4, 7), S(R_CONST, base, XYZW));
      ins(e, OP_MOV, 0, 2, D(R_TEMP, 10, 0xF), S(R_CONST, D3D9_FF_VS_C_ONES, XYZW));
   } else {
      ins(e, OP_SUB, 0, 3, D(R_TEMP, 4, 7), S(R_CONST, base, XYZW), S(R_TEMP, 0, XYZW));
      ins(e, OP_DP3, 0, 3, D(R_TEMP, 5, 1), S(R_TEMP, 4, XYZW), S(R_TEMP, 4, XYZW));
      ins(e, OP_RSQ, 0, 2, D(R_TEMP, 5, 2), S(R_TEMP, 5, XXXX));
      ins(e, OP_MUL, 0, 3, D(R_TEMP, 4, 7), S(R_TEMP, 4, XYZW), S(R_TEMP, 5, YYYY));
      ins(e, OP_RCP, 0, 2, D(R_TEMP, 5, 1), S(R_TEMP, 5, YYYY));
      ins(e, OP_MAD, 0, 4, D(R_TEMP, 5, 4), S(R_CONST, base + 4, ZZZZ), S(R_TEMP, 5, XXXX), S(R_CONST, base + 4, YYYY));
      ins(e, OP_MAD, 0, 4, D(R_TEMP, 5, 4), S(R_TEMP, 5, ZZZZ), S(R_TEMP, 5, XXXX), S(R_CONST, base + 4, XXXX));
      ins(e, OP_RCP, 0, 2, D(R_TEMP, 5, 4), S(R_TEMP, 5, ZZZZ));
      ins(e, OP_SLT, 0, 3, D(R_TEMP, 5, 8), S(R_TEMP, 5, XXXX), S(R_CONST, base + 4, WWWW));
      ins(e, OP_MUL, 0, 3, D(R_TEMP, 10, 0xF), S(R_TEMP, 5, ZZZZ), S(R_TEMP, 5, WWWW));
      if (type == LIGHT_SPOT) {
         ins(e, OP_DP3, 0, 3, D(R_TEMP, 6, 1), NEG(S(R_TEMP, 4, XYZW)), S(R_CONST, base + 6, XYZW));
         ins(e, OP_SUB, 0, 3, D(R_TEMP, 6, 1), S(R_TEMP, 6, XXXX), S(R_CONST, base + 5, YYYY));
         ins(e, OP_MUL, 0, 3, SAT(D(R_TEMP, 6, 1)), S(R_TEMP, 6, XXXX), S(R_CONST, base + 5, WWWW));
         ins(e, OP_POW, 0, 3, D(R_TEMP, 6, 1), S(R_TEMP, 6, XXXX), S(R_CONST, base + 5, XXXX));
         ins(e, OP_MUL, 0, 3, D(R_TEMP, 10, 1), S(R_TEMP, 10, XXXX), S(R_TEMP, 6, XXXX));
      }
   }
   ins(e, OP_DP3, 0, 3, D(R_TEMP, 5, 1), S(R_TEMP, 1, XYZW), S(R_TEMP, 4, XYZW));
   ins(e, OP_MAX, 0, 3, D(R_TEMP, 5, 2), S(R_TEMP, 5, XXXX), S(R_CONST, D3D9_FF_VS_C_ZEROS, XXXX));
   ins(e, OP_MUL, 0, 3, D(R_TEMP, 6, 1), S(R_TEMP, 10, XXXX), S(R_TEMP, 5, YYYY));
   ins(e, OP_MAD, 0, 4, D(R_TEMP, 2, 7), S(R_CONST, base + 1, XYZW), S(R_TEMP, 6, XXXX), S(R_TEMP, 2, XYZW));
   ins(e, OP_MAD, 0, 4, D(R_TEMP, 7, 7), S(R_CONST, base + 3, XYZW), S(R_TEMP, 10, XXXX), S(R_TEMP, 7, XYZW));
   if (k->specular_enable) {
      ins(e, OP_ADD, 0, 3, D(R_TEMP, 6, 7), S(R_TEMP, 4, XYZW), S(R_TEMP, 8, XYZW));
      ins(e, OP_NRM, 0, 2, D(R_TEMP, 6, 7), S(R_TEMP, 6, XYZW));
      ins(e, OP_DP3, 0, 3, D(R_TEMP, 9, 1), S(R_TEMP, 1, XYZW), S(R_TEMP, 6, XYZW));
      ins(e, OP_MAX, 0, 3, D(R_TEMP, 9, 1), S(R_TEMP, 9, XXXX), S(R_CONST, D3D9_FF_VS_C_ZEROS, XXXX));
      ins(e, OP_POW, 0, 3, D(R_TEMP, 9, 1), S(R_TEMP, 9, XXXX), S(R_CONST, D3D9_FF_VS_C_MISC, XXXX));
      ins(e, OP_SLT, 0, 3, D(R_TEMP, 9, 2), S(R_CONST, D3D9_FF_VS_C_ZEROS, XXXX), S(R_TEMP, 5, XXXX));
      ins(e, OP_MUL, 0, 3, D(R_TEMP, 9, 1), S(R_TEMP, 9, XXXX), S(R_TEMP, 9, YYYY));
      ins(e, OP_MUL, 0, 3, D(R_TEMP, 9, 1), S(R_TEMP, 9, XXXX), S(R_TEMP, 10, XXXX));
      ins(e, OP_MAD, 0, 4, D(R_TEMP, 3, 7), S(R_CONST, base + 2, XYZW), S(R_TEMP, 9, XXXX), S(R_TEMP, 3, XYZW));
   }
}

static void
vs_lighting(struct emit *e, const struct d3d9_ff_key *k)
{
   ins(e, OP_MOV, 0, 2, D(R_TEMP, 2, 0xF), S(R_CONST, D3D9_FF_VS_C_ZEROS, XYZW));
   ins(e, OP_MOV, 0, 2, D(R_TEMP, 7, 0xF), S(R_CONST, D3D9_FF_VS_C_ZEROS, XYZW));
   ins(e, OP_MOV, 0, 2, D(R_TEMP, 3, 0xF), S(R_CONST, D3D9_FF_VS_C_ZEROS, XYZW));
   if (k->specular_enable) {
      if (k->local_viewer)
         ins(e, OP_NRM, 0, 2, D(R_TEMP, 8, 7), NEG(S(R_TEMP, 0, XYZW)));
      else
         ins(e, OP_MOV, 0, 2, D(R_TEMP, 8, 0xF), S(R_CONST, D3D9_FF_VS_C_Z1, XYZW));
   }
   for (unsigned i = 0; i < k->num_lights; i++)
      vs_light(e, k, i);

   ins(e, OP_ADD, 0, 3, D(R_TEMP, 4, 0xF), S(R_TEMP, 7, XYZW), S(R_CONST, D3D9_FF_VS_C_GAMB, XYZW));
   ins(e, OP_MUL, 0, 3, D(R_TEMP, 4, 7), S(R_TEMP, 4, XYZW), vs_mat(k, 0));
   ins(e, OP_MAD, 0, 4, D(R_TEMP, 4, 7), vs_mat(k, 1), S(R_TEMP, 2, XYZW), S(R_TEMP, 4, XYZW));
   ins(e, OP_ADD, 0, 3, D(R_TEMP, 4, 7), S(R_TEMP, 4, XYZW), vs_mat(k, 3));
   ins(e, OP_MOV, 0, 2, D(R_TEMP, 4, 8), (vs_mat(k, 1) & ~0x00FF0000u) | (WWWW << 16));
   ins(e, OP_MOV, 0, 2, SAT(D(R_OUT, 1, 0xF)), S(R_TEMP, 4, XYZW));
   if (k->specular_enable) {
      ins(e, OP_MUL, 0, 3, D(R_TEMP, 6, 7), vs_mat(k, 2), S(R_TEMP, 3, XYZW));
      ins(e, OP_MOV, 0, 2, D(R_TEMP, 6, 8), S(R_CONST, D3D9_FF_VS_C_ONES, XYZW));
      ins(e, OP_MOV, 0, 2, SAT(D(R_OUT, 2, 0xF)), S(R_TEMP, 6, XYZW));
   } else {
      ins(e, OP_MOV, 0, 2, D(R_OUT, 2, 0xF), S(R_CONST, D3D9_FF_VS_C_ZEROS, XYZW));
   }
}

static void
vs_texcoord(struct emit *e, const struct d3d9_ff_key *k, unsigned s)
{
   const struct d3d9_ff_stage *st = &k->stage[s];
   unsigned n = st->xform_count;

   switch (st->gen) {
   case 1:
      ins(e, OP_MOV, 0, 2, D(R_TEMP, 11, 0xF), S(R_TEMP, 1, XYZW));
      ins(e, OP_MOV, 0, 2, D(R_TEMP, 11, 8), S(R_CONST, D3D9_FF_VS_C_ONES, XYZW));
      break;
   case 2:
      ins(e, OP_MOV, 0, 2, D(R_TEMP, 11, 0xF), S(R_TEMP, 0, XYZW));
      break;
   case 3:
   case 4:
      ins(e, OP_NRM, 0, 2, D(R_TEMP, 11, 7), S(R_TEMP, 0, XYZW));
      ins(e, OP_DP3, 0, 3, D(R_TEMP, 12, 1), S(R_TEMP, 11, XYZW), S(R_TEMP, 1, XYZW));
      ins(e, OP_MUL, 0, 3, D(R_TEMP, 12, 1), S(R_TEMP, 12, XXXX), S(R_CONST, D3D9_FF_VS_C_MISC, YYYY));
      ins(e, OP_MAD, 0, 4, D(R_TEMP, 11, 7), S(R_TEMP, 1, XYZW), S(R_TEMP, 12, XXXX), S(R_TEMP, 11, XYZW));
      ins(e, OP_MOV, 0, 2, D(R_TEMP, 11, 8), S(R_CONST, D3D9_FF_VS_C_ONES, XYZW));
      if (st->gen == 4) {
         ins(e, OP_ADD, 0, 3, D(R_TEMP, 12, 7), S(R_TEMP, 11, XYZW), S(R_CONST, D3D9_FF_VS_C_Z1, XYZW));
         ins(e, OP_DP3, 0, 3, D(R_TEMP, 12, 1), S(R_TEMP, 12, XYZW), S(R_TEMP, 12, XYZW));
         ins(e, OP_RSQ, 0, 2, D(R_TEMP, 12, 1), S(R_TEMP, 12, XXXX));
         ins(e, OP_MUL, 0, 3, D(R_TEMP, 12, 1), S(R_TEMP, 12, XXXX), S(R_CONST, D3D9_FF_VS_C_MISC, ZZZZ));
         ins(e, OP_MAD, 0, 4, D(R_TEMP, 11, 3), S(R_TEMP, 11, XYZW), S(R_TEMP, 12, XXXX),
             S(R_CONST, D3D9_FF_VS_C_MISC, ZZZZ));
         ins(e, OP_MOV, 0, 2, D(R_TEMP, 11, 4), S(R_CONST, D3D9_FF_VS_C_ZEROS, XYZW));
      }
      break;
   default:
      if (k->tc_mask & (1u << st->texcoord_index))
         ins(e, OP_MOV, 0, 2, D(R_TEMP, 11, 0xF), S(R_IN, 4 + st->texcoord_index, XYZW));
      else
         ins(e, OP_MOV, 0, 2, D(R_TEMP, 11, 0xF), S(R_CONST, D3D9_FF_VS_C_ZEROS, XYZW));
      break;
   }
   if (n == 0) {
      ins(e, OP_MOV, 0, 2, D(R_OUT, 4 + s, 0xF), S(R_TEMP, 11, XYZW));
      return;
   }
   for (unsigned c = n; c < 4; c++)
      ins(e, OP_MOV, 0, 2, D(R_TEMP, 11, 1u << c),
          S(R_CONST, c == n ? D3D9_FF_VS_C_ONES : D3D9_FF_VS_C_ZEROS, XYZW));
   for (unsigned j = 0; j < 4; j++)
      ins(e, OP_DP4, 0, 3, D(R_OUT, 4 + s, 1u << j), S(R_TEMP, 11, XYZW), S(R_CONST, D3D9_FF_VS_C_TEXM + 4 * s + j, XYZW));
}

size_t
d3d9_ff_gen_vs(const struct d3d9_ff_key *k, uint32_t *out)
{
   struct emit e = { out, 0 };
   bool view = vs_needs_view(k), normal = vs_needs_normal(k), fog = k->fog_vertex || k->fog_table;
   uint8_t declared = 0;

   put(&e, 0xFFFE0300u);
   dcl(&e, k->rhw ? USAGE_POSITIONT : USAGE_POSITION, 0, D(R_IN, 0, 0xF));
   if (normal && k->has_normal)
      dcl(&e, USAGE_NORMAL, 0, D(R_IN, 1, 0xF));
   if (k->has_color0)
      dcl(&e, USAGE_COLOR, 0, D(R_IN, 2, 0xF));
   if (k->has_color1)
      dcl(&e, USAGE_COLOR, 1, D(R_IN, 3, 0xF));
   for (unsigned s = 0; s < D3D9_FF_STAGES; s++) {
      unsigned idx = k->stage[s].texcoord_index;

      if (stage_active(&k->stage[s]) && k->stage[s].gen == 0 && (k->tc_mask & (1u << idx)) &&
          !(declared & (1u << idx))) {
         dcl(&e, USAGE_TEXCOORD, idx, D(R_IN, 4 + idx, 0xF));
         declared |= 1u << idx;
      }
   }
   dcl(&e, USAGE_POSITION, 0, D(R_OUT, 0, 0xF));
   dcl(&e, USAGE_COLOR, 0, D(R_OUT, 1, 0xF));
   dcl(&e, USAGE_COLOR, 1, D(R_OUT, 2, 0xF));
   if (fog)
      dcl(&e, USAGE_FOG, 0, D(R_OUT, 3, 0xF));
   for (unsigned s = 0; s < D3D9_FF_STAGES; s++)
      if (stage_active(&k->stage[s]))
         dcl(&e, USAGE_TEXCOORD, s, D(R_OUT, 4 + s, 0xF));

   if (k->rhw) {
      ins(&e, OP_MAD, 0, 4, D(R_TEMP, 13, 3), S(R_IN, 0, XYZW), S(R_CONST, D3D9_FF_VS_C_VP, XYZW), S(R_CONST, D3D9_FF_VS_C_VP, 0xEE));
      ins(&e, OP_MOV, 0, 2, D(R_TEMP, 13, 4), S(R_IN, 0, ZZZZ));
      ins(&e, OP_MOV, 0, 2, D(R_TEMP, 13, 8), S(R_CONST, D3D9_FF_VS_C_VP, WWWW));
      ins(&e, OP_RCP, 0, 2, D(R_TEMP, 14, 1), S(R_IN, 0, WWWW));
      ins(&e, OP_MUL, 0, 3, D(R_OUT, 0, 0xF), S(R_TEMP, 13, XYZW), S(R_TEMP, 14, XXXX));
   } else {
      for (unsigned i = 0; i < 4; i++)
         ins(&e, OP_DP4, 0, 3, D(R_OUT, 0, 1u << i), S(R_IN, 0, XYZW), S(R_CONST, D3D9_FF_VS_C_WVP + i, XYZW));
   }

   if (view) {
      for (unsigned j = 0; j < 3; j++)
         ins(&e, OP_DP4, 0, 3, D(R_TEMP, 0, 1u << j), S(R_IN, 0, XYZW), S(R_CONST, D3D9_FF_VS_C_WV + j, XYZW));
      ins(&e, OP_MOV, 0, 2, D(R_TEMP, 0, 8), S(R_CONST, D3D9_FF_VS_C_ONES, XYZW));
   }
   if (normal) {
      if (k->has_normal) {
         for (unsigned j = 0; j < 3; j++)
            ins(&e, OP_DP3, 0, 3, D(R_TEMP, 1, 1u << j), S(R_IN, 1, XYZW), S(R_CONST, D3D9_FF_VS_C_NM + j, XYZW));
         if (k->normalize || !k->lighting)
            ins(&e, OP_NRM, 0, 2, D(R_TEMP, 1, 7), S(R_TEMP, 1, XYZW));
      } else {
         ins(&e, OP_MOV, 0, 2, D(R_TEMP, 1, 0xF), S(R_CONST, D3D9_FF_VS_C_Z1, XYZW));
      }
   }

   if (k->lighting) {
      vs_lighting(&e, k);
   } else {
      ins(&e, OP_MOV, 0, 2, D(R_OUT, 1, 0xF), k->has_color0 ? S(R_IN, 2, XYZW) : S(R_CONST, D3D9_FF_VS_C_ONES, XYZW));
      ins(&e, OP_MOV, 0, 2, D(R_OUT, 2, 0xF),
          (k->specular_used && k->has_color1) ? S(R_IN, 3, XYZW) : S(R_CONST, D3D9_FF_VS_C_ZEROS, XYZW));
   }

   if (k->fog_table && k->range_fog && !k->rhw) {
      ins(&e, OP_MOV, 0, 2, D(R_OUT, 3, 0xF), S(R_TEMP, 0, XYZW));
   } else if (fog) {
      if (k->rhw) {
         ins(&e, OP_MOV, 0, 2, D(R_TEMP, 4, 1), S(R_IN, 0, ZZZZ));
      } else if (k->range_fog) {
         ins(&e, OP_DP3, 0, 3, D(R_TEMP, 4, 1), S(R_TEMP, 0, XYZW), S(R_TEMP, 0, XYZW));
         ins(&e, OP_RSQ, 0, 2, D(R_TEMP, 4, 2), S(R_TEMP, 4, XXXX));
         ins(&e, OP_RCP, 0, 2, D(R_TEMP, 4, 1), S(R_TEMP, 4, YYYY));
      } else {
         ins(&e, OP_ABS, 0, 2, D(R_TEMP, 4, 1), S(R_TEMP, 0, ZZZZ));
      }
      if (k->fog_vertex) {
         emit_fog(&e, k->fog_vertex, S(R_TEMP, 4, XXXX), 5, D3D9_FF_VS_C_FOG);
         ins(&e, OP_MOV, 0, 2, D(R_OUT, 3, 0xF), S(R_TEMP, 5, XXXX));
      } else {
         ins(&e, OP_MOV, 0, 2, D(R_OUT, 3, 0xF), S(R_TEMP, 4, XXXX));
      }
   }

   for (unsigned s = 0; s < D3D9_FF_STAGES; s++)
      if (stage_active(&k->stage[s]))
         vs_texcoord(&e, k, s);
   put(&e, 0x0000FFFFu);
   return e.n;
}

static uint32_t
ps_arg(struct emit *e, const struct d3d9_ff_key *k, unsigned s, unsigned arg, unsigned scratch)
{
   uint32_t base;

   (void)k;
   switch (arg & 0xF) {
   case TA_DIFFUSE: base = S(R_IN, 0, XYZW); break;
   case TA_TEXTURE: base = S(R_TEMP, 2, XYZW); break;
   case TA_TFACTOR: base = S(R_CONST, D3D9_FF_PS_C_TFACTOR, XYZW); break;
   case TA_SPECULAR: base = S(R_IN, 1, XYZW); break;
   case TA_TEMP: base = S(R_TEMP, 1, XYZW); break;
   case TA_CONSTANT: base = S(R_CONST, D3D9_FF_PS_C_STAGE + s, XYZW); break;
   default: base = S(R_TEMP, 0, XYZW); break;
   }
   if (arg & 0x20u)
      base = (base & ~0x00FF0000u) | (WWWW << 16);
   if (arg & TA_COMPLEMENT) {
      ins(e, OP_SUB, 0, 3, D(R_TEMP, scratch, 0xF), S(R_CONST, D3D9_FF_PS_C_CONSTS, YYYY), base);
      return S(R_TEMP, scratch, XYZW);
   }
   return base;
}

static bool
ps_eval(struct emit *e, unsigned op, unsigned mask, uint32_t a, uint32_t b, uint32_t c)
{
   uint32_t r6 = D(R_TEMP, 6, mask), r4 = D(R_TEMP, 4, mask), r5 = D(R_TEMP, 5, mask);
   uint32_t t4 = S(R_TEMP, 4, XYZW), t5 = S(R_TEMP, 5, XYZW), t6 = S(R_TEMP, 6, XYZW);
   uint32_t one = S(R_CONST, D3D9_FF_PS_C_CONSTS, YYYY), half = S(R_CONST, D3D9_FF_PS_C_CONSTS, ZZZZ);
   uint32_t x2 = S(R_CONST, D3D9_FF_PS_C_SCALE, XXXX), x4 = S(R_CONST, D3D9_FF_PS_C_SCALE, YYYY);
   uint32_t a_a = (a & ~0x00FF0000u) | (WWWW << 16);

   switch (op) {
   case 2: ins(e, OP_MOV, 0, 2, r6, a); break;
   case 3: ins(e, OP_MOV, 0, 2, r6, b); break;
   case 4: ins(e, OP_MUL, 0, 3, r6, a, b); break;
   case 5: ins(e, OP_MUL, 0, 3, r6, a, b); ins(e, OP_MUL, 0, 3, r6, t6, x2); break;
   case 6: ins(e, OP_MUL, 0, 3, r6, a, b); ins(e, OP_MUL, 0, 3, r6, t6, x4); break;
   case 7: ins(e, OP_ADD, 0, 3, r6, a, b); break;
   case 8: ins(e, OP_ADD, 0, 3, r6, a, b); ins(e, OP_SUB, 0, 3, r6, t6, half); break;
   case 9:
      ins(e, OP_ADD, 0, 3, r6, a, b);
      ins(e, OP_SUB, 0, 3, r6, t6, half);
      ins(e, OP_MUL, 0, 3, r6, t6, x2);
      break;
   case 10: ins(e, OP_SUB, 0, 3, r6, a, b); break;
   case 11:
      ins(e, OP_SUB, 0, 3, r5, one, a);
      ins(e, OP_MAD, 0, 4, r6, b, t5, a);
      break;
   case 12: ins(e, OP_LRP, 0, 4, r6, S(R_IN, 0, WWWW), a, b); break;
   case 13: ins(e, OP_LRP, 0, 4, r6, S(R_TEMP, 2, WWWW), a, b); break;
   case 14: ins(e, OP_LRP, 0, 4, r6, S(R_CONST, D3D9_FF_PS_C_TFACTOR, WWWW), a, b); break;
   case 15:
      ins(e, OP_SUB, 0, 3, r5, one, S(R_TEMP, 2, WWWW));
      ins(e, OP_MAD, 0, 4, r6, b, t5, a);
      break;
   case 16: ins(e, OP_LRP, 0, 4, r6, S(R_TEMP, 0, WWWW), a, b); break;
   case 18: ins(e, OP_MAD, 0, 4, r6, a_a, b, a); break;
   case 19:
      ins(e, OP_MUL, 0, 3, r6, a, b);
      ins(e, OP_ADD, 0, 3, r6, t6, a_a);
      break;
   case 20:
      ins(e, OP_SUB, 0, 3, r5, one, a_a);
      ins(e, OP_MAD, 0, 4, r6, t5, b, a);
      break;
   case 21:
      ins(e, OP_SUB, 0, 3, r5, one, a);
      ins(e, OP_MAD, 0, 4, r6, t5, b, a_a);
      break;
   case 24:
      ins(e, OP_SUB, 0, 3, r4, a, half);
      ins(e, OP_SUB, 0, 3, r5, b, half);
      ins(e, OP_DP3, 0, 3, r6, t4, t5);
      ins(e, OP_MUL, 0, 3, r6, t6, x4);
      break;
   case 25: ins(e, OP_MAD, 0, 4, r6, b, c, a); break;
   case 26: ins(e, OP_LRP, 0, 4, r6, a, b, c); break;
   default: return false;
   }
   return true;
}

size_t
d3d9_ff_gen_ps(const struct d3d9_ff_key *k, uint32_t *out)
{
   struct emit e = { out, 0 };
   bool fog = k->fog_vertex || k->fog_table, any = false;
   unsigned prev_bump = 0;

   put(&e, 0xFFFF0300u);
   dcl(&e, USAGE_COLOR, 0, D(R_IN, 0, 0xF));
   if (k->specular_used || k->specular_enable)
      dcl(&e, USAGE_COLOR, 1, D(R_IN, 1, 0xF));
   if (fog)
      dcl(&e, USAGE_FOG, 0, D(R_IN, 2, 0xF));
   for (unsigned s = 0; s < D3D9_FF_STAGES; s++) {
      if (!stage_active(&k->stage[s]))
         continue;
      dcl(&e, USAGE_TEXCOORD, s, D(R_IN, 4 + s, 0xF));
      dcl_sampler(&e, s, k->stage[s].sampler);
   }

   ins(&e, OP_MOV, 0, 2, D(R_TEMP, 0, 0xF), S(R_IN, 0, XYZW));
   ins(&e, OP_MOV, 0, 2, D(R_TEMP, 1, 0xF), S(R_CONST, D3D9_FF_PS_C_CONSTS, XXXX));

   for (unsigned s = 0; s < D3D9_FF_STAGES; s++) {
      const struct d3d9_ff_stage *st = &k->stage[s];
      unsigned dst = st->result_temp ? 1 : 0, cmask = 7, amask = 8;
      uint32_t a, b, c;

      if (st->colorop == D3D9_FF_STAGE_OFF)
         break;
      if (st->colorop == D3D9_FF_STAGE_SKIP)
         continue;
      any = true;
      if (st->sampler) {
         bool proj = st->projected && st->xform_count;

         if (proj || prev_bump) {
            static const uint8_t last[5] = { 0, XXXX, YYYY, ZZZZ, WWWW };

            ins(&e, OP_MOV, 0, 2, D(R_TEMP, 12, 0xF), S(R_IN, 4 + s, XYZW));
            if (proj)
               ins(&e, OP_MOV, 0, 2, D(R_TEMP, 12, 8), S(R_IN, 4 + s, last[st->xform_count]));
            if (prev_bump)
               ins(&e, OP_ADD, 0, 3, D(R_TEMP, 12, 3), S(R_TEMP, 12, XYZW), S(R_TEMP, 3, XYZW));
            ins(&e, OP_TEXLD, proj ? 1 : 0, 3, D(R_TEMP, 2, 0xF), S(R_TEMP, 12, XYZW), S(R_SAMPLER, s, XYZW));
         } else {
            ins(&e, OP_TEXLD, 0, 3, D(R_TEMP, 2, 0xF), S(R_IN, 4 + s, XYZW), S(R_SAMPLER, s, XYZW));
         }
         if (prev_bump == 2)
            ins(&e, OP_MUL, 0, 3, D(R_TEMP, 2, 7), S(R_TEMP, 2, XYZW), S(R_TEMP, 3, ZZZZ));
      }
      if (st->sampler && (st->colorop == 22 || st->colorop == 23)) {
         ins(&e, OP_MUL, 0, 3, D(R_TEMP, 3, 3), S(R_TEMP, 2, XXXX), S(R_CONST, D3D9_FF_PS_C_BUMP + s, 0x44));
         ins(&e, OP_MAD, 0, 4, D(R_TEMP, 3, 3), S(R_TEMP, 2, YYYY), S(R_CONST, D3D9_FF_PS_C_BUMP + s, 0xEE),
             S(R_TEMP, 3, XYZW));
         if (st->colorop == 23)
            ins(&e, OP_MAD, 0, 4, SAT(D(R_TEMP, 3, 4)), S(R_TEMP, 2, ZZZZ), S(R_CONST, D3D9_FF_PS_C_BUMPL + s, XXXX),
                S(R_CONST, D3D9_FF_PS_C_BUMPL + s, YYYY));
         prev_bump = st->colorop == 23 ? 2 : 1;
         continue;
      }
      prev_bump = 0;

      a = ps_arg(&e, k, s, st->colorarg[1], 8);
      b = ps_arg(&e, k, s, st->colorarg[2], 9);
      c = ps_arg(&e, k, s, st->colorarg[0], 10);
      if (st->colorop == 24) {
         cmask = 0xF;
         amask = 0;
      }
      if (ps_eval(&e, st->colorop, cmask, a, b, c))
         ins(&e, OP_MOV, 0, 2, SAT(D(R_TEMP, dst, cmask)), S(R_TEMP, 6, XYZW));
      if (amask && st->alphaop != 1 && st->alphaop != D3D9_FF_STAGE_OFF) {
         a = ps_arg(&e, k, s, st->alphaarg[1], 8);
         b = ps_arg(&e, k, s, st->alphaarg[2], 9);
         c = ps_arg(&e, k, s, st->alphaarg[0], 10);
         if (ps_eval(&e, st->alphaop, amask, a, b, c))
            ins(&e, OP_MOV, 0, 2, SAT(D(R_TEMP, dst, amask)), S(R_TEMP, 6, XYZW));
      }
   }
   (void)any;

   if (k->specular_enable)
      ins(&e, OP_ADD, 0, 3, SAT(D(R_TEMP, 0, 7)), S(R_TEMP, 0, XYZW), S(R_IN, 1, XYZW));
   if (fog) {
      uint32_t f;

      if (k->fog_table) {
         uint32_t d = S(R_IN, 2, XXXX);

         if (k->range_fog && !k->rhw) {
            ins(&e, OP_DP3, 0, 3, D(R_TEMP, 7, 1), S(R_IN, 2, XYZW), S(R_IN, 2, XYZW));
            ins(&e, OP_RSQ, 0, 2, D(R_TEMP, 7, 1), S(R_TEMP, 7, XXXX));
            ins(&e, OP_RCP, 0, 2, D(R_TEMP, 7, 1), S(R_TEMP, 7, XXXX));
            d = S(R_TEMP, 7, XXXX);
         }
         emit_fog(&e, k->fog_table, d, 5, D3D9_FF_PS_C_FOG);
         f = S(R_TEMP, 5, XXXX);
      } else {
         f = S(R_IN, 2, XXXX);
      }
      ins(&e, OP_LRP, 0, 4, D(R_TEMP, 0, 7), f, S(R_TEMP, 0, XYZW), S(R_CONST, D3D9_FF_PS_C_FOGCOLOR, XYZW));
   }
   ins(&e, OP_MOV, 0, 2, D(R_COLOROUT, 0, 0xF), S(R_TEMP, 0, XYZW));
   put(&e, 0x0000FFFFu);
   return e.n;
}
