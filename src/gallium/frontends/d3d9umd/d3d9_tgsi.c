/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 shader model 1.x-3.0 to TGSI translation
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <assert.h>
#include <string.h>

#include "pipe/p_shader_tokens.h"
#include "tgsi/tgsi_ureg.h"
#include "util/u_memory.h"

#include "d3d9_shader.h"
#include "d3d9_sm.h"

#define MAX_TEMPS 64
#define MAX_LOOP_DEPTH 4
#define MAX_LABELS 64
#define MAX_OUTPUTS 16

enum usage
{
   USAGE_POSITION = 0,
   USAGE_BLENDWEIGHT,
   USAGE_BLENDINDICES,
   USAGE_NORMAL,
   USAGE_PSIZE,
   USAGE_TEXCOORD,
   USAGE_TANGENT,
   USAGE_BINORMAL,
   USAGE_TESSFACTOR,
   USAGE_POSITIONT,
   USAGE_COLOR,
   USAGE_FOG,
   USAGE_DEPTH,
   USAGE_SAMPLE,
};

struct loop_state
{
   bool is_rep;
   struct ureg_dst counter;
   struct ureg_src step;
   unsigned label;
};

struct call_fixup
{
   unsigned d3d_label;
   unsigned token;
};

struct label_pos
{
   unsigned d3d_label;
   unsigned insn;
};

struct sx
{
   struct ureg_program *ureg;
   struct d3d9_shader_info *info;
   const struct d3d9_sm_parser *parser;
   bool is_ps;
   bool error;

   struct ureg_dst temps[MAX_TEMPS];
   bool temp_ready[MAX_TEMPS];
   struct ureg_dst ps_texture[8];
   bool ps_texture_ready[8];

   struct ureg_src inputs[2][D3D9_SHADER_MAX_INPUTS];
   bool input_ready[2][D3D9_SHADER_MAX_INPUTS];
   struct ureg_src misc[2];
   bool misc_ready[2];

   struct ureg_dst outputs[MAX_OUTPUTS];
   bool output_ready[MAX_OUTPUTS];
   struct ureg_dst rastout[3];
   bool rastout_ready[3];
   struct ureg_dst attrout[2];
   bool attrout_ready[2];
   struct ureg_dst texout[8];
   bool texout_ready[8];
   struct ureg_dst colorout[4];
   bool colorout_ready[4];
   struct ureg_dst depthout;
   bool depthout_ready;

   struct ureg_src samplers[D3D9_SHADER_MAX_SAMPLERS];
   bool sampler_ready[D3D9_SHADER_MAX_SAMPLERS];

   struct ureg_src def_float[D3D9_CB_FLOAT_COUNT];
   bool has_def_float[D3D9_CB_FLOAT_COUNT];
   struct ureg_src def_int[D3D9_CB_INT_COUNT];
   bool has_def_int[D3D9_CB_INT_COUNT];
   struct ureg_src def_bool[D3D9_CB_BOOL_COUNT];
   bool has_def_bool[D3D9_CB_BOOL_COUNT];

   struct ureg_dst addr;
   bool addr_ready;
   struct ureg_dst loop_addr;
   bool loop_addr_ready;

   struct loop_state loops[MAX_LOOP_DEPTH];
   unsigned loop_depth;

   struct call_fixup calls[MAX_LABELS];
   unsigned num_calls;
   struct label_pos labels[MAX_LABELS];
   unsigned num_labels;
   bool inside_sub;
   bool last_was_ret;

   unsigned clip_mask;
   struct ureg_dst pos_real, pos_tmp;
   bool pos_ready;
};

static void
fail(struct sx *sx)
{
   sx->error = true;
}

static bool
usage_semantic(unsigned usage, unsigned index, bool vs_output, enum tgsi_semantic *semantic, unsigned *out_index)
{
   *out_index = index;
   switch (usage) {
   case USAGE_POSITION:
      *semantic = TGSI_SEMANTIC_POSITION;
      *out_index = 0;
      return vs_output;
   case USAGE_PSIZE:
      *semantic = TGSI_SEMANTIC_PSIZE;
      *out_index = 0;
      return true;
   case USAGE_COLOR:
      *semantic = TGSI_SEMANTIC_COLOR;
      return index < 2;
   case USAGE_TEXCOORD:
      *semantic = TGSI_SEMANTIC_GENERIC;
      *out_index = D3D9_GENERIC_TEXCOORD + index;
      return index < 16;
   case USAGE_FOG:
      *semantic = TGSI_SEMANTIC_GENERIC;
      *out_index = D3D9_GENERIC_FOG + index;
      return index < 4;
   case USAGE_NORMAL:
   case USAGE_TANGENT:
   case USAGE_BINORMAL:
   case USAGE_DEPTH:
   case USAGE_SAMPLE:
   case USAGE_BLENDWEIGHT:
   case USAGE_BLENDINDICES:
   case USAGE_TESSFACTOR:
      *semantic = TGSI_SEMANTIC_GENERIC;
      *out_index = 20 + 4 * (usage - USAGE_BLENDWEIGHT) + index;
      return index < 4;
   default:
      return false;
   }
}

static enum tgsi_texture_type
sampler_target(unsigned type)
{
   switch (type) {
   case D3D9_SAMP_CUBE:
      return TGSI_TEXTURE_CUBE;
   case D3D9_SAMP_VOLUME:
      return TGSI_TEXTURE_3D;
   default:
      return TGSI_TEXTURE_2D;
   }
}

static struct ureg_src
get_sampler(struct sx *sx, unsigned index)
{
   if (index >= D3D9_SHADER_MAX_SAMPLERS) {
      fail(sx);
      return ureg_imm1f(sx->ureg, 0.0f);
   }
   if (!sx->sampler_ready[index]) {
      unsigned type = sx->info->sampler_type[index] ? sx->info->sampler_type[index] : D3D9_SAMP_2D;

      sx->info->sampler_type[index] = type;
      sx->info->sampler_mask |= 1u << index;
      ureg_DECL_sampler(sx->ureg, index);
      sx->samplers[index] = ureg_DECL_sampler_view(sx->ureg, index, sampler_target(type), TGSI_RETURN_TYPE_FLOAT,
                                                   TGSI_RETURN_TYPE_FLOAT, TGSI_RETURN_TYPE_FLOAT,
                                                   TGSI_RETURN_TYPE_FLOAT);
      sx->sampler_ready[index] = true;
   }
   return sx->samplers[index];
}

static struct ureg_dst
get_temp(struct sx *sx, unsigned num)
{
   if (num >= MAX_TEMPS) {
      fail(sx);
      num = 0;
   }
   if (!sx->temp_ready[num]) {
      sx->temps[num] = ureg_DECL_temporary(sx->ureg);
      sx->temp_ready[num] = true;
   }
   return sx->temps[num];
}

static struct ureg_src
get_ps_input(struct sx *sx, unsigned type, unsigned num, bool texture)
{
   enum tgsi_semantic semantic = texture ? TGSI_SEMANTIC_GENERIC : TGSI_SEMANTIC_COLOR;
   unsigned slot = texture ? 1 : 0;

   if (num >= D3D9_SHADER_MAX_INPUTS) {
      fail(sx);
      return ureg_imm1f(sx->ureg, 0.0f);
   }
   if (!sx->input_ready[slot][num]) {
      sx->inputs[slot][num] = ureg_DECL_fs_input(sx->ureg, semantic, num,
                                                  texture ? TGSI_INTERPOLATE_PERSPECTIVE : TGSI_INTERPOLATE_COLOR);
      sx->input_ready[slot][num] = true;
   }
   (void)type;
   return sx->inputs[slot][num];
}

static struct ureg_src
get_ps_texture(struct sx *sx, unsigned num)
{
   if (sx->parser->major == 1 && sx->parser->minor >= 4)
      return get_ps_input(sx, D3D9_SMR_TEXTURE, num, true);
   if (num >= 8) {
      fail(sx);
      return ureg_imm1f(sx->ureg, 0.0f);
   }
   if (!sx->ps_texture_ready[num]) {
      sx->ps_texture[num] = ureg_DECL_temporary(sx->ureg);
      ureg_MOV(sx->ureg, sx->ps_texture[num], get_ps_input(sx, D3D9_SMR_TEXTURE, num, true));
      sx->ps_texture_ready[num] = true;
   }
   return ureg_src(sx->ps_texture[num]);
}

static struct ureg_dst
decl_pos(struct sx *sx)
{
   if (!sx->pos_ready) {
      sx->pos_real = ureg_DECL_output(sx->ureg, TGSI_SEMANTIC_POSITION, 0);
      sx->pos_ready = true;
      if (sx->clip_mask)
         sx->pos_tmp = ureg_DECL_temporary(sx->ureg);
   }
   return sx->clip_mask ? sx->pos_tmp : sx->pos_real;
}

static struct ureg_dst
get_output(struct sx *sx, struct ureg_dst *slot, bool *ready, enum tgsi_semantic semantic, unsigned index)
{
   if (!*ready) {
      *slot = ureg_DECL_output(sx->ureg, semantic, index);
      *ready = true;
   }
   return *slot;
}

static struct ureg_src
const_src(struct sx *sx, unsigned index)
{
   struct ureg_src src = ureg_src_register(TGSI_FILE_CONSTANT, index);

   return ureg_src_dimension(src, 0);
}

static struct ureg_src
fetch_register(struct sx *sx, const struct d3d9_sm_param *p)
{
   struct ureg_src src;

   switch (p->type) {
   case D3D9_SMR_TEMP:
      return ureg_src(get_temp(sx, p->num));
   case D3D9_SMR_INPUT:
      if (sx->is_ps)
         return get_ps_input(sx, p->type, p->num, false);
      if (p->num >= D3D9_SHADER_MAX_INPUTS) {
         fail(sx);
         return ureg_imm1f(sx->ureg, 0.0f);
      }
      if (!sx->input_ready[0][p->num]) {
         sx->inputs[0][p->num] = ureg_DECL_vs_input(sx->ureg, p->num);
         sx->input_ready[0][p->num] = true;
      }
      return sx->inputs[0][p->num];
   case D3D9_SMR_TEXTURE:
      if (sx->is_ps)
         return get_ps_texture(sx, p->num);
      if (!sx->addr_ready) {
         fail(sx);
         return ureg_imm1f(sx->ureg, 0.0f);
      }
      return ureg_src(sx->addr);
   case D3D9_SMR_CONST:
      if (p->num >= D3D9_CB_FLOAT_COUNT) {
         fail(sx);
         return ureg_imm1f(sx->ureg, 0.0f);
      }
      if (p->relative) {
         struct ureg_src addr;

         if (p->rel.type == D3D9_SMR_LOOP) {
            if (!sx->loop_addr_ready) {
               fail(sx);
               return ureg_imm1f(sx->ureg, 0.0f);
            }
            addr = ureg_scalar(ureg_src(sx->loop_addr), TGSI_SWIZZLE_X);
         } else {
            if (!sx->addr_ready) {
               fail(sx);
               return ureg_imm1f(sx->ureg, 0.0f);
            }
            addr = ureg_scalar(ureg_src(sx->addr), (p->rel.swizzle & 3));
         }
         src = ureg_src_register(TGSI_FILE_CONSTANT, p->num);
         src = ureg_src_indirect(src, addr);
         return ureg_src_dimension(src, 0);
      }
      if (sx->has_def_float[p->num])
         return sx->def_float[p->num];
      return const_src(sx, D3D9_CB_FLOAT_BASE + p->num);
   case D3D9_SMR_CONSTINT:
      if (p->num >= D3D9_CB_INT_COUNT) {
         fail(sx);
         return ureg_imm1f(sx->ureg, 0.0f);
      }
      return sx->has_def_int[p->num] ? sx->def_int[p->num] : const_src(sx, D3D9_CB_INT_BASE + p->num);
   case D3D9_SMR_CONSTBOOL:
      if (p->num >= D3D9_CB_BOOL_COUNT) {
         fail(sx);
         return ureg_imm1f(sx->ureg, 0.0f);
      }
      return sx->has_def_bool[p->num] ? sx->def_bool[p->num] : const_src(sx, D3D9_CB_BOOL_BASE + p->num);
   case D3D9_SMR_MISC:
      if (!sx->is_ps || p->num > 1) {
         fail(sx);
         return ureg_imm1f(sx->ureg, 0.0f);
      }
      if (!sx->misc_ready[p->num]) {
         if (p->num == 0) {
            sx->misc[0] = ureg_DECL_fs_input(sx->ureg, TGSI_SEMANTIC_POSITION, 0, TGSI_INTERPOLATE_LINEAR);
         } else {
            sx->misc[1] = ureg_DECL_fs_input(sx->ureg, TGSI_SEMANTIC_FACE, 0, TGSI_INTERPOLATE_CONSTANT);
         }
         sx->misc_ready[p->num] = true;
      }
      return sx->misc[p->num];
   default:
      fail(sx);
      return ureg_imm1f(sx->ureg, 0.0f);
   }
}

static struct ureg_src
fetch_src(struct sx *sx, const struct d3d9_sm_param *p)
{
   struct ureg_src src = fetch_register(sx, p);
   unsigned s = p->swizzle;
   struct ureg_dst tmp;

   src = ureg_swizzle(src, s & 3, (s >> 2) & 3, (s >> 4) & 3, (s >> 6) & 3);

   switch (p->modifier) {
   case D3D9_SMOD_NONE:
      break;
   case D3D9_SMOD_NEG:
      src = ureg_negate(src);
      break;
   case D3D9_SMOD_ABS:
      src = ureg_abs(src);
      break;
   case D3D9_SMOD_ABSNEG:
      src = ureg_negate(ureg_abs(src));
      break;
   case D3D9_SMOD_COMP:
      tmp = ureg_DECL_temporary(sx->ureg);
      ureg_ADD(sx->ureg, tmp, ureg_imm1f(sx->ureg, 1.0f), ureg_negate(src));
      src = ureg_src(tmp);
      break;
   case D3D9_SMOD_BIAS:
   case D3D9_SMOD_BIASNEG:
      tmp = ureg_DECL_temporary(sx->ureg);
      ureg_ADD(sx->ureg, tmp, src, ureg_imm1f(sx->ureg, -0.5f));
      src = ureg_src(tmp);
      if (p->modifier == D3D9_SMOD_BIASNEG)
         src = ureg_negate(src);
      break;
   case D3D9_SMOD_SIGN:
   case D3D9_SMOD_SIGNNEG:
      tmp = ureg_DECL_temporary(sx->ureg);
      ureg_MAD(sx->ureg, tmp, src, ureg_imm1f(sx->ureg, 2.0f), ureg_imm1f(sx->ureg, -1.0f));
      src = ureg_src(tmp);
      if (p->modifier == D3D9_SMOD_SIGNNEG)
         src = ureg_negate(src);
      break;
   case D3D9_SMOD_X2:
   case D3D9_SMOD_X2NEG:
      tmp = ureg_DECL_temporary(sx->ureg);
      ureg_MUL(sx->ureg, tmp, src, ureg_imm1f(sx->ureg, 2.0f));
      src = ureg_src(tmp);
      if (p->modifier == D3D9_SMOD_X2NEG)
         src = ureg_negate(src);
      break;
   case D3D9_SMOD_DZ:
   case D3D9_SMOD_DW: {
      struct ureg_dst rcp = ureg_DECL_temporary(sx->ureg);
      unsigned comp = p->modifier == D3D9_SMOD_DZ ? TGSI_SWIZZLE_Z : TGSI_SWIZZLE_W;

      tmp = ureg_DECL_temporary(sx->ureg);
      ureg_RCP(sx->ureg, ureg_writemask(rcp, TGSI_WRITEMASK_X), ureg_scalar(src, comp));
      ureg_MUL(sx->ureg, tmp, src, ureg_scalar(ureg_src(rcp), TGSI_SWIZZLE_X));
      src = ureg_src(tmp);
      break;
   }
   default:
      fail(sx);
      break;
   }
   return src;
}

static struct ureg_dst
fetch_dst(struct sx *sx, const struct d3d9_sm_param *p)
{
   struct ureg_dst dst;
   struct ureg_program *ureg = sx->ureg;

   switch (p->type) {
   case D3D9_SMR_TEMP:
      dst = get_temp(sx, p->num);
      break;
   case D3D9_SMR_TEXTURE:
      if (sx->is_ps) {
         if (p->num >= 8) {
            fail(sx);
            return ureg_dst_undef();
         }
         if (!sx->ps_texture_ready[p->num]) {
            sx->ps_texture[p->num] = ureg_DECL_temporary(ureg);
            sx->ps_texture_ready[p->num] = true;
         }
         dst = sx->ps_texture[p->num];
      } else {
         if (!sx->addr_ready) {
            sx->addr = ureg_DECL_address(ureg);
            sx->addr_ready = true;
         }
         dst = sx->addr;
      }
      break;
   case D3D9_SMR_RASTOUT:
      if (sx->is_ps || p->num > 2) {
         fail(sx);
         return ureg_dst_undef();
      }
      if (p->num == 0)
         dst = decl_pos(sx);
      else if (p->num == 1)
         dst = get_output(sx, &sx->rastout[1], &sx->rastout_ready[1], TGSI_SEMANTIC_GENERIC, D3D9_GENERIC_FOG);
      else
         dst = get_output(sx, &sx->rastout[2], &sx->rastout_ready[2], TGSI_SEMANTIC_PSIZE, 0);
      break;
   case D3D9_SMR_ATTROUT:
      if (sx->is_ps || p->num > 1) {
         fail(sx);
         return ureg_dst_undef();
      }
      dst = get_output(sx, &sx->attrout[p->num], &sx->attrout_ready[p->num], TGSI_SEMANTIC_COLOR, p->num);
      break;
   case D3D9_SMR_OUTPUT:
      if (sx->is_ps || p->num >= MAX_OUTPUTS) {
         fail(sx);
         return ureg_dst_undef();
      }
      if (sx->parser->major < 3) {
         if (p->num >= 8) {
            fail(sx);
            return ureg_dst_undef();
         }
         dst = get_output(sx, &sx->texout[p->num], &sx->texout_ready[p->num], TGSI_SEMANTIC_GENERIC,
                          D3D9_GENERIC_TEXCOORD + p->num);
      } else {
         if (!sx->output_ready[p->num]) {
            fail(sx);
            return ureg_dst_undef();
         }
         dst = sx->outputs[p->num];
      }
      break;
   case D3D9_SMR_COLOROUT:
      if (!sx->is_ps || p->num > 3) {
         fail(sx);
         return ureg_dst_undef();
      }
      dst = get_output(sx, &sx->colorout[p->num], &sx->colorout_ready[p->num], TGSI_SEMANTIC_COLOR, p->num);
      break;
   case D3D9_SMR_DEPTHOUT:
      if (!sx->is_ps) {
         fail(sx);
         return ureg_dst_undef();
      }
      dst = get_output(sx, &sx->depthout, &sx->depthout_ready, TGSI_SEMANTIC_POSITION, 0);
      sx->info->writes_depth = true;
      dst = ureg_writemask(dst, TGSI_WRITEMASK_Z);
      return (p->result_mod & D3D9_RMOD_SATURATE) ? ureg_saturate(dst) : dst;
   default:
      fail(sx);
      return ureg_dst_undef();
   }
   dst = ureg_writemask(dst, p->mask);
   if (p->result_mod & D3D9_RMOD_SATURATE)
      dst = ureg_saturate(dst);
   return dst;
}

static void
apply_shift(struct sx *sx, const struct d3d9_sm_insn *insn, struct ureg_dst dst)
{
   float scale;

   if (!insn->dst.shift)
      return;
   scale = insn->dst.shift > 0 ? (float)(1 << insn->dst.shift) : 1.0f / (float)(1 << -insn->dst.shift);
   ureg_MUL(sx->ureg, dst, ureg_src(dst), ureg_imm1f(sx->ureg, scale));
}

static void
emit(struct sx *sx, enum tgsi_opcode op, struct ureg_dst dst, const struct ureg_src *src, unsigned nsrc)
{
   ureg_insn(sx->ureg, op, &dst, 1, src, nsrc, 0);
}

static void
emit_texture(struct sx *sx, enum tgsi_opcode op, struct ureg_dst dst, const struct ureg_src *src, unsigned nsrc,
             unsigned sampler)
{
   struct ureg_src args[5];
   unsigned i;

   for (i = 0; i < nsrc; i++)
      args[i] = src[i];
   args[nsrc] = get_sampler(sx, sampler);
   ureg_tex_insn(sx->ureg, op, &dst, 1, sampler_target(sx->info->sampler_type[sampler]), NULL, 0, args, nsrc + 1);
}

static void
translate_dcl(struct sx *sx, const struct d3d9_sm_insn *insn)
{
   const struct d3d9_sm_param *p = &insn->dst;
   enum tgsi_semantic semantic;
   unsigned index;

   switch (p->type) {
   case D3D9_SMR_SAMPLER:
      if (p->num < D3D9_SHADER_MAX_SAMPLERS) {
         sx->info->sampler_type[p->num] = insn->sampler_type ? insn->sampler_type : D3D9_SAMP_2D;
         get_sampler(sx, p->num);
      } else {
         fail(sx);
      }
      break;
   case D3D9_SMR_INPUT:
   case D3D9_SMR_TEXTURE:
      if (sx->is_ps) {
         bool texture = p->type == D3D9_SMR_TEXTURE;

         if (p->num >= D3D9_SHADER_MAX_INPUTS || !usage_semantic(insn->usage, insn->usage_index, false, &semantic,
                                                                 &index)) {
            fail(sx);
            break;
         }
         if (sx->parser->major < 3) {
            get_ps_input(sx, p->type, p->num, texture);
         } else {
            sx->inputs[0][p->num] = ureg_DECL_fs_input(sx->ureg, semantic, index,
                                                      semantic == TGSI_SEMANTIC_COLOR ? TGSI_INTERPOLATE_COLOR
                                                                                      : TGSI_INTERPOLATE_PERSPECTIVE);
            sx->input_ready[0][p->num] = true;
         }
      } else {
         if (p->type != D3D9_SMR_INPUT || p->num >= D3D9_SHADER_MAX_INPUTS ||
             sx->info->num_inputs >= D3D9_SHADER_MAX_INPUTS) {
            fail(sx);
            break;
         }
         sx->inputs[0][p->num] = ureg_DECL_vs_input(sx->ureg, p->num);
         sx->input_ready[0][p->num] = true;
         sx->info->inputs[sx->info->num_inputs].reg = p->num;
         sx->info->inputs[sx->info->num_inputs].usage = insn->usage;
         sx->info->inputs[sx->info->num_inputs].index = insn->usage_index;
         sx->info->num_inputs++;
      }
      break;
   case D3D9_SMR_OUTPUT:
      if (sx->is_ps || sx->parser->major < 3) {
         break;
      }
      if (p->num >= MAX_OUTPUTS || !usage_semantic(insn->usage, insn->usage_index, true, &semantic, &index)) {
         fail(sx);
         break;
      }
      if (semantic == TGSI_SEMANTIC_POSITION && index == 0)
         sx->outputs[p->num] = decl_pos(sx);
      else
         sx->outputs[p->num] = ureg_DECL_output(sx->ureg, semantic, index);
      sx->output_ready[p->num] = true;
      break;
   case D3D9_SMR_MISC:
      fetch_register(sx, p);
      break;
   default:
      fail(sx);
      break;
   }
}

static void
translate_def(struct sx *sx, const struct d3d9_sm_insn *insn)
{
   const struct d3d9_sm_param *p = &insn->dst;
   float f[4];

   switch (insn->opcode) {
   case D3D9_SIO_DEF:
      if (p->type != D3D9_SMR_CONST || p->num >= D3D9_CB_FLOAT_COUNT) {
         fail(sx);
         return;
      }
      memcpy(f, insn->def, sizeof(f));
      sx->def_float[p->num] = ureg_imm4f(sx->ureg, f[0], f[1], f[2], f[3]);
      sx->has_def_float[p->num] = true;
      break;
   case D3D9_SIO_DEFI:
      if (p->type != D3D9_SMR_CONSTINT || p->num >= D3D9_CB_INT_COUNT) {
         fail(sx);
         return;
      }
      sx->def_int[p->num] = ureg_imm4u(sx->ureg, insn->def[0], insn->def[1], insn->def[2], insn->def[3]);
      sx->has_def_int[p->num] = true;
      break;
   default:
      if (p->type != D3D9_SMR_CONSTBOOL || p->num >= D3D9_CB_BOOL_COUNT) {
         fail(sx);
         return;
      }
      sx->def_bool[p->num] = ureg_imm1f(sx->ureg, insn->def[0] ? 1.0f : 0.0f);
      sx->has_def_bool[p->num] = true;
      break;
   }
}

static void
matrix_multiply(struct sx *sx, const struct d3d9_sm_insn *insn, struct ureg_dst dst, unsigned rows, bool dp4)
{
   struct ureg_src s0 = fetch_src(sx, &insn->src[0]);
   unsigned i;

   for (i = 0; i < rows; i++) {
      struct d3d9_sm_param row = insn->src[1];
      struct ureg_src s1;
      struct ureg_src args[2];

      row.num += i;
      s1 = fetch_src(sx, &row);
      args[0] = s0;
      args[1] = s1;
      emit(sx, dp4 ? TGSI_OPCODE_DP4 : TGSI_OPCODE_DP3, ureg_writemask(dst, dst.WriteMask & (1u << i)), args, 2);
   }
}

static void
begin_loop(struct sx *sx, const struct d3d9_sm_insn *insn)
{
   struct loop_state *loop;
   struct ureg_dst tmp;
   struct ureg_src count;
   unsigned label = 0;
   bool is_rep = insn->opcode == D3D9_SIO_REP;

   if (sx->loop_depth >= MAX_LOOP_DEPTH) {
      fail(sx);
      return;
   }
   loop = &sx->loops[sx->loop_depth++];
   loop->is_rep = is_rep;
   tmp = ureg_DECL_temporary(sx->ureg);
   loop->counter = tmp;
   count = fetch_src(sx, &insn->src[is_rep ? 0 : 1]);
   ureg_MOV(sx->ureg, ureg_writemask(tmp, TGSI_WRITEMASK_X), ureg_scalar(count, is_rep ? TGSI_SWIZZLE_X : TGSI_SWIZZLE_X));
   if (!is_rep) {
      ureg_MOV(sx->ureg, ureg_writemask(tmp, TGSI_WRITEMASK_Y), ureg_scalar(count, TGSI_SWIZZLE_Y));
      loop->step = ureg_scalar(count, TGSI_SWIZZLE_Z);
      if (!sx->loop_addr_ready) {
         sx->loop_addr = ureg_DECL_address(sx->ureg);
         sx->loop_addr_ready = true;
      }
   }
   ureg_insn(sx->ureg, TGSI_OPCODE_BGNLOOP, NULL, 0, NULL, 0, 0);
   ureg_UIF(sx->ureg, ureg_scalar(ureg_src(tmp), TGSI_SWIZZLE_X), &label);
   ureg_UADD(sx->ureg, ureg_writemask(tmp, TGSI_WRITEMASK_X), ureg_scalar(ureg_src(tmp), TGSI_SWIZZLE_X),
             ureg_imm1u(sx->ureg, 0xFFFFFFFFu));
   if (!is_rep)
      ureg_UARL(sx->ureg, ureg_writemask(sx->loop_addr, TGSI_WRITEMASK_X),
                ureg_scalar(ureg_src(tmp), TGSI_SWIZZLE_Y));
   ureg_ELSE(sx->ureg, &label);
   ureg_BRK(sx->ureg);
   ureg_ENDIF(sx->ureg);
}

static void
end_loop(struct sx *sx, const struct d3d9_sm_insn *insn)
{
   struct loop_state *loop;
   unsigned label = 0;

   if (!sx->loop_depth) {
      fail(sx);
      return;
   }
   loop = &sx->loops[--sx->loop_depth];
   if (!loop->is_rep) {
      struct ureg_dst y = ureg_writemask(loop->counter, TGSI_WRITEMASK_Y);

      ureg_UADD(sx->ureg, y, ureg_scalar(ureg_src(loop->counter), TGSI_SWIZZLE_Y), loop->step);
   }
   ureg_ENDLOOP(sx->ureg, &label);
   ureg_release_temporary(sx->ureg, loop->counter);
   (void)insn;
}

static struct ureg_src
compare(struct sx *sx, unsigned control, struct ureg_src a, struct ureg_src b)
{
   struct ureg_dst tmp = ureg_DECL_temporary(sx->ureg);
   struct ureg_dst x = ureg_writemask(tmp, TGSI_WRITEMASK_X);
   struct ureg_src args[2];
   enum tgsi_opcode op;

   a = ureg_scalar(a, TGSI_SWIZZLE_X);
   b = ureg_scalar(b, TGSI_SWIZZLE_X);
   switch (control) {
   case 1:
      op = TGSI_OPCODE_SLT;
      args[0] = b;
      args[1] = a;
      break;
   case 2:
      op = TGSI_OPCODE_SEQ;
      args[0] = a;
      args[1] = b;
      break;
   case 3:
      op = TGSI_OPCODE_SGE;
      args[0] = a;
      args[1] = b;
      break;
   case 4:
      op = TGSI_OPCODE_SLT;
      args[0] = a;
      args[1] = b;
      break;
   case 5:
      op = TGSI_OPCODE_SNE;
      args[0] = a;
      args[1] = b;
      break;
   case 6:
      op = TGSI_OPCODE_SGE;
      args[0] = b;
      args[1] = a;
      break;
   default:
      fail(sx);
      op = TGSI_OPCODE_SEQ;
      args[0] = a;
      args[1] = b;
      break;
   }
   emit(sx, op, x, args, 2);
   return ureg_scalar(ureg_src(tmp), TGSI_SWIZZLE_X);
}

static void
translate_insn(struct sx *sx, const struct d3d9_sm_insn *insn)
{
   struct ureg_program *ureg = sx->ureg;
   struct ureg_src s[D3D9_SM_MAX_SRC];
   struct ureg_dst dst = ureg_dst_undef();
   struct ureg_src args[4];
   unsigned i, label = 0;
   bool has_dst = insn->ndst && insn->opcode != D3D9_SIO_TEXKILL;

   if (insn->predicated) {
      fail(sx);
      return;
   }
   sx->last_was_ret = false;
   if (has_dst) {
      if (insn->opcode == D3D9_SIO_MOV && !sx->is_ps && insn->dst.type == D3D9_SMR_TEXTURE) {
         if (!sx->addr_ready) {
            sx->addr = ureg_DECL_address(ureg);
            sx->addr_ready = true;
         }
         s[0] = fetch_src(sx, &insn->src[0]);
         ureg_ARL(ureg, ureg_writemask(sx->addr, TGSI_WRITEMASK_X), s[0]);
         return;
      }
      if (insn->opcode == D3D9_SIO_MOVA) {
         if (!sx->addr_ready) {
            sx->addr = ureg_DECL_address(ureg);
            sx->addr_ready = true;
         }
         s[0] = fetch_src(sx, &insn->src[0]);
         ureg_ARR(ureg, ureg_writemask(sx->addr, TGSI_WRITEMASK_X), s[0]);
         return;
      }
   }
   if (insn->opcode != D3D9_SIO_TEXKILL && insn->opcode != D3D9_SIO_TEX && insn->opcode != D3D9_SIO_TEXCOORD) {
      for (i = 0; i < insn->nsrc; i++) {
         unsigned type = insn->src[i].type;

         if (type != D3D9_SMR_LABEL && type != D3D9_SMR_LOOP && type != D3D9_SMR_SAMPLER)
            s[i] = fetch_src(sx, &insn->src[i]);
      }
   }
   if (has_dst && insn->opcode != D3D9_SIO_TEX && insn->opcode != D3D9_SIO_TEXCOORD)
      dst = fetch_dst(sx, &insn->dst);
   if (sx->error)
      return;

   switch (insn->opcode) {
   case D3D9_SIO_NOP:
      return;
   case D3D9_SIO_MOV:
      emit(sx, TGSI_OPCODE_MOV, dst, s, 1);
      break;
   case D3D9_SIO_ADD:
      emit(sx, TGSI_OPCODE_ADD, dst, s, 2);
      break;
   case D3D9_SIO_SUB:
      s[1] = ureg_negate(s[1]);
      emit(sx, TGSI_OPCODE_ADD, dst, s, 2);
      break;
   case D3D9_SIO_MAD:
      emit(sx, TGSI_OPCODE_MAD, dst, s, 3);
      break;
   case D3D9_SIO_MUL:
      emit(sx, TGSI_OPCODE_MUL, dst, s, 2);
      break;
   case D3D9_SIO_RCP:
      emit(sx, TGSI_OPCODE_RCP, dst, s, 1);
      break;
   case D3D9_SIO_RSQ:
      emit(sx, TGSI_OPCODE_RSQ, dst, s, 1);
      break;
   case D3D9_SIO_DP3:
      emit(sx, TGSI_OPCODE_DP3, dst, s, 2);
      break;
   case D3D9_SIO_DP4:
      emit(sx, TGSI_OPCODE_DP4, dst, s, 2);
      break;
   case D3D9_SIO_MIN:
      emit(sx, TGSI_OPCODE_MIN, dst, s, 2);
      break;
   case D3D9_SIO_MAX:
      emit(sx, TGSI_OPCODE_MAX, dst, s, 2);
      break;
   case D3D9_SIO_SLT:
      emit(sx, TGSI_OPCODE_SLT, dst, s, 2);
      break;
   case D3D9_SIO_SGE:
      emit(sx, TGSI_OPCODE_SGE, dst, s, 2);
      break;
   case D3D9_SIO_EXP:
   case D3D9_SIO_EXPP:
      emit(sx, TGSI_OPCODE_EX2, dst, s, 1);
      break;
   case D3D9_SIO_LOG:
   case D3D9_SIO_LOGP:
      s[0] = ureg_abs(s[0]);
      emit(sx, TGSI_OPCODE_LG2, dst, s, 1);
      break;
   case D3D9_SIO_LIT:
      emit(sx, TGSI_OPCODE_LIT, dst, s, 1);
      break;
   case D3D9_SIO_DST:
      emit(sx, TGSI_OPCODE_DST, dst, s, 2);
      break;
   case D3D9_SIO_LRP:
      emit(sx, TGSI_OPCODE_LRP, dst, s, 3);
      break;
   case D3D9_SIO_FRC:
      emit(sx, TGSI_OPCODE_FRC, dst, s, 1);
      break;
   case D3D9_SIO_M4x4:
      matrix_multiply(sx, insn, ureg_writemask(dst, dst.WriteMask), 4, true);
      break;
   case D3D9_SIO_M4x3:
      matrix_multiply(sx, insn, dst, 3, true);
      break;
   case D3D9_SIO_M3x4:
      matrix_multiply(sx, insn, dst, 4, false);
      break;
   case D3D9_SIO_M3x3:
      matrix_multiply(sx, insn, dst, 3, false);
      break;
   case D3D9_SIO_M3x2:
      matrix_multiply(sx, insn, dst, 2, false);
      break;
   case D3D9_SIO_POW:
      args[0] = ureg_abs(s[0]);
      args[1] = s[1];
      emit(sx, TGSI_OPCODE_POW, dst, args, 2);
      break;
   case D3D9_SIO_CRS: {
      struct ureg_dst tmp = ureg_DECL_temporary(ureg);

      args[0] = ureg_swizzle(s[0], TGSI_SWIZZLE_Y, TGSI_SWIZZLE_Z, TGSI_SWIZZLE_X, TGSI_SWIZZLE_W);
      args[1] = ureg_swizzle(s[1], TGSI_SWIZZLE_Z, TGSI_SWIZZLE_X, TGSI_SWIZZLE_Y, TGSI_SWIZZLE_W);
      emit(sx, TGSI_OPCODE_MUL, tmp, args, 2);
      args[0] = ureg_negate(ureg_swizzle(s[0], TGSI_SWIZZLE_Z, TGSI_SWIZZLE_X, TGSI_SWIZZLE_Y, TGSI_SWIZZLE_W));
      args[1] = ureg_swizzle(s[1], TGSI_SWIZZLE_Y, TGSI_SWIZZLE_Z, TGSI_SWIZZLE_X, TGSI_SWIZZLE_W);
      args[2] = ureg_src(tmp);
      emit(sx, TGSI_OPCODE_MAD, dst, args, 3);
      ureg_release_temporary(ureg, tmp);
      break;
   }
   case D3D9_SIO_SGN:
      emit(sx, TGSI_OPCODE_SSG, dst, s, 1);
      break;
   case D3D9_SIO_ABS:
      s[0] = ureg_abs(s[0]);
      emit(sx, TGSI_OPCODE_MOV, dst, s, 1);
      break;
   case D3D9_SIO_NRM: {
      struct ureg_dst tmp = ureg_DECL_temporary(ureg);
      struct ureg_dst x = ureg_writemask(tmp, TGSI_WRITEMASK_X);

      args[0] = s[0];
      args[1] = s[0];
      emit(sx, TGSI_OPCODE_DP3, x, args, 2);
      args[0] = ureg_scalar(ureg_src(tmp), TGSI_SWIZZLE_X);
      emit(sx, TGSI_OPCODE_RSQ, x, args, 1);
      args[0] = s[0];
      args[1] = ureg_scalar(ureg_src(tmp), TGSI_SWIZZLE_X);
      emit(sx, TGSI_OPCODE_MUL, dst, args, 2);
      ureg_release_temporary(ureg, tmp);
      break;
   }
   case D3D9_SIO_SINCOS:
      if (dst.WriteMask & TGSI_WRITEMASK_X)
         emit(sx, TGSI_OPCODE_COS, ureg_writemask(dst, TGSI_WRITEMASK_X), s, 1);
      if (dst.WriteMask & TGSI_WRITEMASK_Y)
         emit(sx, TGSI_OPCODE_SIN, ureg_writemask(dst, TGSI_WRITEMASK_Y), s, 1);
      break;
   case D3D9_SIO_CMP:
      args[0] = s[0];
      args[1] = s[2];
      args[2] = s[1];
      emit(sx, TGSI_OPCODE_CMP, dst, args, 3);
      break;
   case D3D9_SIO_CND: {
      struct ureg_dst tmp = ureg_DECL_temporary(ureg);

      args[0] = ureg_imm1f(ureg, 0.5f);
      args[1] = ureg_negate(s[0]);
      emit(sx, TGSI_OPCODE_ADD, tmp, args, 2);
      args[0] = ureg_src(tmp);
      args[1] = s[1];
      args[2] = s[2];
      emit(sx, TGSI_OPCODE_CMP, dst, args, 3);
      ureg_release_temporary(ureg, tmp);
      break;
   }
   case D3D9_SIO_DP2ADD: {
      struct ureg_dst tmp = ureg_DECL_temporary(ureg);

      args[0] = s[0];
      args[1] = s[1];
      emit(sx, TGSI_OPCODE_DP2, ureg_writemask(tmp, TGSI_WRITEMASK_X), args, 2);
      args[0] = ureg_scalar(ureg_src(tmp), TGSI_SWIZZLE_X);
      args[1] = s[2];
      emit(sx, TGSI_OPCODE_ADD, dst, args, 2);
      ureg_release_temporary(ureg, tmp);
      break;
   }
   case D3D9_SIO_DSX:
      emit(sx, TGSI_OPCODE_DDX, dst, s, 1);
      break;
   case D3D9_SIO_DSY:
      emit(sx, TGSI_OPCODE_DDY, dst, s, 1);
      break;
   case D3D9_SIO_TEX: {
      unsigned num = insn->dst.num;

      if (!sx->is_ps) {
         fail(sx);
         return;
      }
      if (sx->parser->major >= 2) {
         enum tgsi_opcode op = TGSI_OPCODE_TEX;

         if (insn->src[1].type != D3D9_SMR_SAMPLER) {
            fail(sx);
            return;
         }
         dst = fetch_dst(sx, &insn->dst);
         if (insn->control & D3D9_TEXLD_PROJECT)
            op = TGSI_OPCODE_TXP;
         else if (insn->control & D3D9_TEXLD_BIAS)
            op = TGSI_OPCODE_TXB;
         s[0] = fetch_src(sx, &insn->src[0]);
         emit_texture(sx, op, dst, s, 1, insn->src[1].num);
      } else if (sx->parser->major == 1 && sx->parser->minor >= 4) {
         dst = fetch_dst(sx, &insn->dst);
         s[0] = fetch_src(sx, &insn->src[0]);
         emit_texture(sx, TGSI_OPCODE_TEX, dst, s, 1, num);
      } else {
         dst = fetch_dst(sx, &insn->dst);
         s[0] = get_ps_input(sx, D3D9_SMR_TEXTURE, num, true);
         emit_texture(sx, TGSI_OPCODE_TEX, dst, s, 1, num);
      }
      break;
   }
   case D3D9_SIO_TEXLDL:
      if (insn->src[1].type != D3D9_SMR_SAMPLER) {
         fail(sx);
         return;
      }
      emit_texture(sx, TGSI_OPCODE_TXL, dst, s, 1, insn->src[1].num);
      break;
   case D3D9_SIO_TEXLDD:
      if (insn->src[1].type != D3D9_SMR_SAMPLER) {
         fail(sx);
         return;
      }
      args[0] = s[0];
      args[1] = s[2];
      args[2] = s[3];
      emit_texture(sx, TGSI_OPCODE_TXD, dst, args, 3, insn->src[1].num);
      break;
   case D3D9_SIO_TEXCOORD: {
      struct ureg_src coord;

      dst = fetch_dst(sx, &insn->dst);
      if (sx->parser->major == 1 && sx->parser->minor >= 4) {
         coord = fetch_src(sx, &insn->src[0]);
      } else {
         coord = get_ps_input(sx, D3D9_SMR_TEXTURE, insn->dst.num, true);
         dst = ureg_saturate(dst);
      }
      emit(sx, TGSI_OPCODE_MOV, dst, &coord, 1);
      break;
   }
   case D3D9_SIO_TEXKILL: {
      struct ureg_src coord;

      if (insn->dst.type == D3D9_SMR_TEXTURE)
         coord = get_ps_input(sx, D3D9_SMR_TEXTURE, insn->dst.num, true);
      else
         coord = ureg_src(get_temp(sx, insn->dst.num));
      coord = ureg_swizzle(coord, TGSI_SWIZZLE_X, TGSI_SWIZZLE_Y, TGSI_SWIZZLE_Z, TGSI_SWIZZLE_Z);
      ureg_KILL_IF(ureg, coord);
      sx->info->uses_kill = true;
      break;
   }
   case D3D9_SIO_IF:
      ureg_UIF(ureg, ureg_scalar(s[0], TGSI_SWIZZLE_X), &label);
      return;
   case D3D9_SIO_IFC:
      ureg_UIF(ureg, compare(sx, insn->control, s[0], s[1]), &label);
      return;
   case D3D9_SIO_ELSE:
      ureg_ELSE(ureg, &label);
      return;
   case D3D9_SIO_ENDIF:
      ureg_ENDIF(ureg);
      return;
   case D3D9_SIO_BREAK:
      ureg_BRK(ureg);
      return;
   case D3D9_SIO_BREAKC:
      ureg_UIF(ureg, compare(sx, insn->control, s[0], s[1]), &label);
      ureg_BRK(ureg);
      ureg_ENDIF(ureg);
      return;
   case D3D9_SIO_REP:
   case D3D9_SIO_LOOP:
      begin_loop(sx, insn);
      return;
   case D3D9_SIO_ENDREP:
   case D3D9_SIO_ENDLOOP:
      end_loop(sx, insn);
      return;
   case D3D9_SIO_RET:
      ureg_RET(ureg);
      sx->last_was_ret = true;
      return;
   case D3D9_SIO_LABEL:
      if (sx->num_labels >= MAX_LABELS) {
         fail(sx);
         return;
      }
      if (sx->inside_sub) {
         ureg_ENDSUB(ureg);
      } else if (!sx->last_was_ret) {
         ureg_RET(ureg);
      }
      sx->labels[sx->num_labels].d3d_label = insn->src[0].num;
      sx->labels[sx->num_labels].insn = ureg_get_instruction_number(ureg);
      sx->num_labels++;
      ureg_BGNSUB(ureg);
      sx->inside_sub = true;
      return;
   case D3D9_SIO_CALL:
   case D3D9_SIO_CALLNZ: {
      unsigned token = 0;

      if (sx->num_calls >= MAX_LABELS) {
         fail(sx);
         return;
      }
      if (insn->opcode == D3D9_SIO_CALLNZ)
         ureg_UIF(ureg, ureg_scalar(s[1], TGSI_SWIZZLE_X), &label);
      ureg_CAL(ureg, &token);
      if (insn->opcode == D3D9_SIO_CALLNZ)
         ureg_ENDIF(ureg);
      sx->calls[sx->num_calls].d3d_label = insn->src[0].num;
      sx->calls[sx->num_calls].token = token;
      sx->num_calls++;
      return;
   }
   default:
      fail(sx);
      return;
   }
   if (has_dst && insn->opcode != D3D9_SIO_SINCOS)
      apply_shift(sx, insn, dst);
}

static void
init_state(struct sx *sx, struct ureg_program *ureg, struct d3d9_shader_info *info, const struct d3d9_sm_parser *parser)
{
   memset(sx, 0, sizeof(*sx));
   sx->ureg = ureg;
   sx->info = info;
   sx->parser = parser;
   sx->is_ps = parser->type == D3D9_SM_PIXEL;
}

struct tgsi_token *
d3d9_shader_translate(const uint32_t *code, size_t count, struct d3d9_shader_info *info, unsigned clip_mask)
{
   struct d3d9_sm_parser parser;
   struct d3d9_sm_insn insn;
   struct ureg_program *ureg;
   struct sx *sx;
   struct tgsi_token *tokens = NULL;
   unsigned nr_tokens, i, j;
   int ret;

   memset(info, 0, sizeof(*info));
   if (!d3d9_sm_init(&parser, code, count))
      return NULL;
   info->type = parser.type;
   info->major = parser.major;
   info->minor = parser.minor;
   if (parser.type == D3D9_SM_VERTEX && parser.major < 2) {
      static const struct { uint8_t usage; uint8_t index; } legacy[] = {
         {USAGE_POSITION, 0}, {USAGE_BLENDWEIGHT, 0}, {USAGE_BLENDINDICES, 0}, {USAGE_NORMAL, 0},
         {USAGE_PSIZE, 0},    {USAGE_COLOR, 0},       {USAGE_COLOR, 1},        {USAGE_TEXCOORD, 0},
         {USAGE_TEXCOORD, 1}, {USAGE_TEXCOORD, 2},    {USAGE_TEXCOORD, 3},     {USAGE_TEXCOORD, 4},
         {USAGE_TEXCOORD, 5}, {USAGE_TEXCOORD, 6},    {USAGE_TEXCOORD, 7},     {USAGE_POSITION, 1},
      };

      for (i = 0; i < ARRAY_SIZE(legacy); i++) {
         info->inputs[i].reg = i;
         info->inputs[i].usage = legacy[i].usage;
         info->inputs[i].index = legacy[i].index;
      }
      info->num_inputs = ARRAY_SIZE(legacy);
   }

   ureg = ureg_create(parser.type == D3D9_SM_PIXEL ? MESA_SHADER_FRAGMENT : MESA_SHADER_VERTEX);
   if (!ureg)
      return NULL;
   sx = CALLOC_STRUCT(sx);
   if (!sx) {
      ureg_destroy(ureg);
      return NULL;
   }
   init_state(sx, ureg, info, &parser);
   sx->clip_mask = clip_mask & ((1u << D3D9_CB_CLIP_COUNT) - 1);
   if (sx->is_ps) {
      ureg_property(ureg, TGSI_PROPERTY_FS_COORD_ORIGIN, TGSI_FS_COORD_ORIGIN_UPPER_LEFT);
      ureg_property(ureg, TGSI_PROPERTY_FS_COORD_PIXEL_CENTER, TGSI_FS_COORD_PIXEL_CENTER_INTEGER);
   }
   ureg_DECL_constant2D(ureg, 0, D3D9_CB_TOTAL - 1, 0);
   if (sx->is_ps && sx->clip_mask) {
      for (i = 0; i < 2; i++) {
         if (sx->clip_mask >> (4 * i))
            ureg_KILL_IF(ureg, ureg_DECL_fs_input(ureg, TGSI_SEMANTIC_GENERIC, D3D9_GENERIC_CLIP + i,
                                                  TGSI_INTERPOLATE_PERSPECTIVE));
      }
   }

   while ((ret = d3d9_sm_next(&parser, &insn)) > 0 && !sx->error) {
      switch (insn.opcode) {
      case D3D9_SIO_DCL:
         translate_dcl(sx, &insn);
         break;
      case D3D9_SIO_DEF:
      case D3D9_SIO_DEFI:
      case D3D9_SIO_DEFB:
         translate_def(sx, &insn);
         break;
      default:
         translate_insn(sx, &insn);
         break;
      }
   }
   if (ret < 0 || sx->error || sx->loop_depth)
      goto out;

   if (sx->is_ps && parser.major == 1 && sx->temp_ready[0]) {
      struct ureg_dst out = get_output(sx, &sx->colorout[0], &sx->colorout_ready[0], TGSI_SEMANTIC_COLOR, 0);

      ureg_MOV(ureg, out, ureg_src(sx->temps[0]));
   }
   if (!sx->is_ps && sx->clip_mask && sx->pos_ready) {
      if (sx->inside_sub || sx->num_labels || sx->last_was_ret)
         goto out;
      ureg_MOV(ureg, sx->pos_real, ureg_src(sx->pos_tmp));
      for (i = 0; i < 2; i++) {
         struct ureg_dst out;

         if (!(sx->clip_mask >> (4 * i)))
            continue;
         out = ureg_DECL_output(ureg, TGSI_SEMANTIC_GENERIC, D3D9_GENERIC_CLIP + i);
         for (j = 0; j < 4; j++) {
            unsigned plane = 4 * i + j;

            if (plane < D3D9_CB_CLIP_COUNT && (sx->clip_mask & (1u << plane)))
               ureg_DP4(ureg, ureg_writemask(out, 1u << j), ureg_src(sx->pos_tmp),
                        const_src(sx, D3D9_CB_CLIP_BASE + plane));
            else
               ureg_MOV(ureg, ureg_writemask(out, 1u << j), ureg_imm1f(ureg, 1.0f));
         }
      }
   }
   if (sx->inside_sub)
      ureg_ENDSUB(ureg);
   ureg_END(ureg);

   for (i = 0; i < sx->num_calls; i++) {
      for (j = 0; j < sx->num_labels; j++) {
         if (sx->calls[i].d3d_label == sx->labels[j].d3d_label) {
            ureg_fixup_label(ureg, sx->calls[i].token, sx->labels[j].insn);
            break;
         }
      }
      if (j == sx->num_labels)
         goto out;
   }
   tokens = (struct tgsi_token *)ureg_get_tokens(ureg, &nr_tokens);

out:
   ureg_destroy(ureg);
   FREE(sx);
   return tokens;
}
