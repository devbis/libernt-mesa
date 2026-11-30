/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 shader model 1.x-3.0 bytecode decoder
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <string.h>

#include "d3d9_sm.h"

#define SM_OPCODE_MASK 0x0000FFFFu
#define SM_CONTROL_SHIFT 16
#define SM_LENGTH_SHIFT 24
#define SM_PREDICATED 0x10000000u
#define SM_COMMENT 0xFFFEu
#define SM_END 0xFFFFu
#define SM_REL_ADDR 0x00002000u

static uint8_t
sm_regtype(uint32_t token)
{
   return ((token >> 28) & 0x7) | ((token >> 8) & 0x18);
}

static bool
sm_operands(const struct d3d9_sm_parser *parser, uint32_t opcode, unsigned *ndst, unsigned *nsrc)
{
   static const struct
   {
      uint8_t dst;
      uint8_t src;
   } table[] = {
      [D3D9_SIO_NOP] = {0, 0},     [D3D9_SIO_MOV] = {1, 1},    [D3D9_SIO_ADD] = {1, 2},
      [D3D9_SIO_SUB] = {1, 2},     [D3D9_SIO_MAD] = {1, 3},    [D3D9_SIO_MUL] = {1, 2},
      [D3D9_SIO_RCP] = {1, 1},     [D3D9_SIO_RSQ] = {1, 1},    [D3D9_SIO_DP3] = {1, 2},
      [D3D9_SIO_DP4] = {1, 2},     [D3D9_SIO_MIN] = {1, 2},    [D3D9_SIO_MAX] = {1, 2},
      [D3D9_SIO_SLT] = {1, 2},     [D3D9_SIO_SGE] = {1, 2},    [D3D9_SIO_EXP] = {1, 1},
      [D3D9_SIO_LOG] = {1, 1},     [D3D9_SIO_LIT] = {1, 1},    [D3D9_SIO_DST] = {1, 2},
      [D3D9_SIO_LRP] = {1, 3},     [D3D9_SIO_FRC] = {1, 1},    [D3D9_SIO_M4x4] = {1, 2},
      [D3D9_SIO_M4x3] = {1, 2},    [D3D9_SIO_M3x4] = {1, 2},   [D3D9_SIO_M3x3] = {1, 2},
      [D3D9_SIO_M3x2] = {1, 2},    [D3D9_SIO_CALL] = {0, 1},   [D3D9_SIO_CALLNZ] = {0, 2},
      [D3D9_SIO_LOOP] = {0, 2},    [D3D9_SIO_RET] = {0, 0},    [D3D9_SIO_ENDLOOP] = {0, 0},
      [D3D9_SIO_LABEL] = {0, 1},   [D3D9_SIO_POW] = {1, 2},    [D3D9_SIO_CRS] = {1, 2},
      [D3D9_SIO_SGN] = {1, 3},     [D3D9_SIO_ABS] = {1, 1},    [D3D9_SIO_NRM] = {1, 1},
      [D3D9_SIO_REP] = {0, 1},     [D3D9_SIO_ENDREP] = {0, 0}, [D3D9_SIO_IF] = {0, 1},
      [D3D9_SIO_IFC] = {0, 2},     [D3D9_SIO_ELSE] = {0, 0},   [D3D9_SIO_ENDIF] = {0, 0},
      [D3D9_SIO_BREAK] = {0, 0},   [D3D9_SIO_BREAKC] = {0, 2}, [D3D9_SIO_MOVA] = {1, 1},
      [D3D9_SIO_EXPP] = {1, 1},    [D3D9_SIO_LOGP] = {1, 1},   [D3D9_SIO_CND] = {1, 3},
      [D3D9_SIO_CMP] = {1, 3},     [D3D9_SIO_DP2ADD] = {1, 3}, [D3D9_SIO_DSX] = {1, 1},
      [D3D9_SIO_DSY] = {1, 1},     [D3D9_SIO_TEXLDD] = {1, 4}, [D3D9_SIO_SETP] = {1, 2},
      [D3D9_SIO_TEXLDL] = {1, 2},  [D3D9_SIO_BREAKP] = {0, 1}, [D3D9_SIO_TEXKILL] = {1, 0},
   };

   if (opcode == D3D9_SIO_SINCOS) {
      *ndst = 1;
      *nsrc = parser->major >= 3 ? 1 : 3;
      return true;
   }
   if (opcode == D3D9_SIO_TEXCOORD) {
      *ndst = 1;
      *nsrc = parser->major >= 2 || (parser->major == 1 && parser->minor >= 4) ? 1 : 0;
      return true;
   }
   if (opcode == D3D9_SIO_TEX) {
      *ndst = 1;
      if (parser->major >= 2)
         *nsrc = 2;
      else
         *nsrc = (parser->major == 1 && parser->minor >= 4) ? 1 : 0;
      return true;
   }
   if (opcode >= sizeof(table) / sizeof(table[0]) || (table[opcode].dst == 0 && table[opcode].src == 0 &&
                                                       opcode != D3D9_SIO_NOP && opcode != D3D9_SIO_RET &&
                                                       opcode != D3D9_SIO_ENDLOOP && opcode != D3D9_SIO_ENDREP &&
                                                       opcode != D3D9_SIO_ELSE && opcode != D3D9_SIO_ENDIF &&
                                                       opcode != D3D9_SIO_BREAK))
      return false;
   *ndst = table[opcode].dst;
   *nsrc = table[opcode].src;
   return true;
}

static void
sm_decode_param(uint32_t token, bool dst, struct d3d9_sm_param *param)
{
   memset(param, 0, sizeof(*param));
   param->type = sm_regtype(token);
   param->num = token & 0x7FF;
   param->relative = !!(token & SM_REL_ADDR);
   if (dst) {
      param->mask = (token >> 16) & 0xF;
      param->result_mod = (token >> 20) & 0xF;
      param->shift = (int8_t)(((token >> 24) & 0xF) ^ 8) - 8;
   } else {
      param->swizzle = (token >> 16) & 0xFF;
      param->modifier = (token >> 24) & 0xF;
   }
}

static bool
sm_read_param(const struct d3d9_sm_parser *parser, const uint32_t **cur, const uint32_t *limit, bool dst,
              struct d3d9_sm_param *param)
{
   if (*cur >= limit)
      return false;
   sm_decode_param(*(*cur)++, dst, param);
   if (!param->relative)
      return true;
   if (parser->major >= 2) {
      if (*cur >= limit)
         return false;
      param->rel.type = sm_regtype(**cur);
      param->rel.num = **cur & 0x7FF;
      param->rel.swizzle = (**cur >> 16) & 0xFF;
      ++*cur;
   } else {
      param->rel.type = D3D9_SMR_ADDR;
      param->rel.num = 0;
      param->rel.swizzle = 0;
   }
   return true;
}

bool
d3d9_sm_init(struct d3d9_sm_parser *parser, const uint32_t *tokens, size_t count)
{
   uint32_t version;

   memset(parser, 0, sizeof(*parser));
   if (!tokens || count < 2)
      return false;
   version = tokens[0];
   parser->type = version >> 16;
   if (parser->type != D3D9_SM_VERTEX && parser->type != D3D9_SM_PIXEL)
      return false;
   parser->major = (version >> 8) & 0xFF;
   parser->minor = version & 0xFF;
   if (parser->major < 1 || parser->major > 3)
      return false;
   parser->cur = tokens + 1;
   parser->end = tokens + count;
   return true;
}

int
d3d9_sm_next(struct d3d9_sm_parser *parser, struct d3d9_sm_insn *insn)
{
   const uint32_t *cur, *limit;
   uint32_t token, opcode, length;
   unsigned ndst, nsrc, i;

   for (;;) {
      if (parser->cur >= parser->end)
         return -1;
      token = *parser->cur;
      opcode = token & SM_OPCODE_MASK;
      if (opcode == SM_END)
         return 0;
      if (opcode != SM_COMMENT)
         break;
      length = (token >> 16) & 0x7FFF;
      if ((size_t)(parser->end - parser->cur) < (size_t)length + 1)
         return -1;
      parser->cur += length + 1;
   }

   memset(insn, 0, sizeof(*insn));
   insn->opcode = opcode;
   insn->control = (token >> SM_CONTROL_SHIFT) & 0xFF;
   insn->predicated = !!(token & SM_PREDICATED);
   cur = parser->cur + 1;

   if (opcode == D3D9_SIO_DCL || opcode == D3D9_SIO_DEF || opcode == D3D9_SIO_DEFI || opcode == D3D9_SIO_DEFB) {
      unsigned values = opcode == D3D9_SIO_DEFB ? 1 : (opcode == D3D9_SIO_DCL ? 0 : 4);

      if (parser->end - cur < (ptrdiff_t)(1 + values + (opcode == D3D9_SIO_DCL ? 1 : 0)))
         return -1;
      if (opcode == D3D9_SIO_DCL) {
         uint32_t usage = *cur++;

         insn->usage = usage & 0x1F;
         insn->usage_index = (usage >> 16) & 0xF;
         insn->sampler_type = (usage >> 27) & 0xF;
      }
      sm_decode_param(*cur++, true, &insn->dst);
      insn->ndst = 1;
      for (i = 0; i < values; i++)
         insn->def[i] = *cur++;
      parser->cur = cur;
      return 1;
   }

   if (!sm_operands(parser, opcode, &ndst, &nsrc))
      return -1;
   if (parser->major >= 2) {
      length = (token >> SM_LENGTH_SHIFT) & 0xF;
      if ((size_t)(parser->end - parser->cur) < (size_t)length + 1)
         return -1;
      limit = parser->cur + 1 + length;
   } else {
      limit = parser->end;
   }
   insn->ndst = ndst;
   insn->nsrc = nsrc;
   if (nsrc > D3D9_SM_MAX_SRC)
      return -1;
   if (ndst && !sm_read_param(parser, &cur, limit, true, &insn->dst))
      return -1;
   for (i = 0; i < nsrc; i++)
      if (!sm_read_param(parser, &cur, limit, false, &insn->src[i]))
         return -1;
   if (insn->predicated && !sm_read_param(parser, &cur, limit, false, &insn->pred))
      return -1;
   if (parser->major >= 2)
      cur = limit;
   parser->cur = cur;
   return 1;
}
