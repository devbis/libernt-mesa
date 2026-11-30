/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 shader model 1.x-3.0 bytecode decoder
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef D3D9_SM_H
#define D3D9_SM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define D3D9_SM_VERTEX 0xFFFEu
#define D3D9_SM_PIXEL 0xFFFFu
#define D3D9_SM_MAX_SRC 4

enum d3d9_sm_opcode
{
   D3D9_SIO_NOP = 0,
   D3D9_SIO_MOV = 1,
   D3D9_SIO_ADD = 2,
   D3D9_SIO_SUB = 3,
   D3D9_SIO_MAD = 4,
   D3D9_SIO_MUL = 5,
   D3D9_SIO_RCP = 6,
   D3D9_SIO_RSQ = 7,
   D3D9_SIO_DP3 = 8,
   D3D9_SIO_DP4 = 9,
   D3D9_SIO_MIN = 10,
   D3D9_SIO_MAX = 11,
   D3D9_SIO_SLT = 12,
   D3D9_SIO_SGE = 13,
   D3D9_SIO_EXP = 14,
   D3D9_SIO_LOG = 15,
   D3D9_SIO_LIT = 16,
   D3D9_SIO_DST = 17,
   D3D9_SIO_LRP = 18,
   D3D9_SIO_FRC = 19,
   D3D9_SIO_M4x4 = 20,
   D3D9_SIO_M4x3 = 21,
   D3D9_SIO_M3x4 = 22,
   D3D9_SIO_M3x3 = 23,
   D3D9_SIO_M3x2 = 24,
   D3D9_SIO_CALL = 25,
   D3D9_SIO_CALLNZ = 26,
   D3D9_SIO_LOOP = 27,
   D3D9_SIO_RET = 28,
   D3D9_SIO_ENDLOOP = 29,
   D3D9_SIO_LABEL = 30,
   D3D9_SIO_DCL = 31,
   D3D9_SIO_POW = 32,
   D3D9_SIO_CRS = 33,
   D3D9_SIO_SGN = 34,
   D3D9_SIO_ABS = 35,
   D3D9_SIO_NRM = 36,
   D3D9_SIO_SINCOS = 37,
   D3D9_SIO_REP = 38,
   D3D9_SIO_ENDREP = 39,
   D3D9_SIO_IF = 40,
   D3D9_SIO_IFC = 41,
   D3D9_SIO_ELSE = 42,
   D3D9_SIO_ENDIF = 43,
   D3D9_SIO_BREAK = 44,
   D3D9_SIO_BREAKC = 45,
   D3D9_SIO_MOVA = 46,
   D3D9_SIO_DEFB = 47,
   D3D9_SIO_DEFI = 48,
   D3D9_SIO_TEXCOORD = 64,
   D3D9_SIO_TEXKILL = 65,
   D3D9_SIO_TEX = 66,
   D3D9_SIO_EXPP = 78,
   D3D9_SIO_LOGP = 79,
   D3D9_SIO_CND = 80,
   D3D9_SIO_DEF = 81,
   D3D9_SIO_CMP = 88,
   D3D9_SIO_DP2ADD = 90,
   D3D9_SIO_DSX = 91,
   D3D9_SIO_DSY = 92,
   D3D9_SIO_TEXLDD = 93,
   D3D9_SIO_SETP = 94,
   D3D9_SIO_TEXLDL = 95,
   D3D9_SIO_BREAKP = 96,
};

enum d3d9_sm_regtype
{
   D3D9_SMR_TEMP = 0,
   D3D9_SMR_INPUT = 1,
   D3D9_SMR_CONST = 2,
   D3D9_SMR_ADDR = 3,
   D3D9_SMR_TEXTURE = 3,
   D3D9_SMR_RASTOUT = 4,
   D3D9_SMR_ATTROUT = 5,
   D3D9_SMR_OUTPUT = 6,
   D3D9_SMR_CONSTINT = 7,
   D3D9_SMR_COLOROUT = 8,
   D3D9_SMR_DEPTHOUT = 9,
   D3D9_SMR_SAMPLER = 10,
   D3D9_SMR_CONST2 = 11,
   D3D9_SMR_CONST3 = 12,
   D3D9_SMR_CONST4 = 13,
   D3D9_SMR_CONSTBOOL = 14,
   D3D9_SMR_LOOP = 15,
   D3D9_SMR_TEMPFLOAT16 = 16,
   D3D9_SMR_MISC = 17,
   D3D9_SMR_LABEL = 18,
   D3D9_SMR_PREDICATE = 19,
};

enum d3d9_sm_srcmod
{
   D3D9_SMOD_NONE = 0,
   D3D9_SMOD_NEG = 1,
   D3D9_SMOD_BIAS = 2,
   D3D9_SMOD_BIASNEG = 3,
   D3D9_SMOD_SIGN = 4,
   D3D9_SMOD_SIGNNEG = 5,
   D3D9_SMOD_COMP = 6,
   D3D9_SMOD_X2 = 7,
   D3D9_SMOD_X2NEG = 8,
   D3D9_SMOD_DZ = 9,
   D3D9_SMOD_DW = 10,
   D3D9_SMOD_ABS = 11,
   D3D9_SMOD_ABSNEG = 12,
   D3D9_SMOD_NOT = 13,
};

#define D3D9_RMOD_SATURATE 1u
#define D3D9_RMOD_PARTIAL 2u
#define D3D9_RMOD_CENTROID 4u

enum d3d9_sm_sampler_type
{
   D3D9_SAMP_UNKNOWN = 0,
   D3D9_SAMP_2D = 2,
   D3D9_SAMP_CUBE = 3,
   D3D9_SAMP_VOLUME = 4,
};

#define D3D9_TEXLD_PROJECT 1u
#define D3D9_TEXLD_BIAS 2u

struct d3d9_sm_rel
{
   uint8_t type;
   uint16_t num;
   uint8_t swizzle;
};

struct d3d9_sm_param
{
   uint8_t type;
   uint16_t num;
   bool relative;
   uint8_t swizzle;
   uint8_t mask;
   uint8_t modifier;
   uint8_t result_mod;
   int8_t shift;
   struct d3d9_sm_rel rel;
};

struct d3d9_sm_insn
{
   uint16_t opcode;
   uint8_t control;
   bool predicated;
   uint8_t ndst;
   uint8_t nsrc;
   struct d3d9_sm_param dst;
   struct d3d9_sm_param src[D3D9_SM_MAX_SRC];
   struct d3d9_sm_param pred;
   uint32_t usage;
   uint32_t usage_index;
   uint32_t sampler_type;
   uint32_t def[4];
};

struct d3d9_sm_parser
{
   const uint32_t *cur;
   const uint32_t *end;
   uint32_t type;
   uint32_t major;
   uint32_t minor;
};

bool d3d9_sm_init(struct d3d9_sm_parser *parser, const uint32_t *tokens, size_t count);

/* 1: instruction decoded, 0: end of shader, -1: malformed or unsupported. */
int d3d9_sm_next(struct d3d9_sm_parser *parser, struct d3d9_sm_insn *insn);

#endif
