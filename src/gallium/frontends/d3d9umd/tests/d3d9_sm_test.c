/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Host test for the Direct3D 9 shader bytecode decoder
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <stdio.h>

#include "../d3d9_sm.h"

static int failures;

#define CHECK(cond) \
   do { \
      if (!(cond)) { \
         printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); \
         failures++; \
      } \
   } while (0)

static void
test_vs3(void)
{
   static const uint32_t code[] = {
      0xFFFE0300,
      0x0002FFFE, 0x00000000, 0x00000000,
      0x0200001F, 0x80000000, 0x900F0000,
      0x02000001, 0xE00F0000, 0x90E40000,
      0x0000FFFF,
   };
   struct d3d9_sm_parser p;
   struct d3d9_sm_insn i;

   CHECK(d3d9_sm_init(&p, code, sizeof(code) / 4));
   CHECK(p.type == D3D9_SM_VERTEX && p.major == 3 && p.minor == 0);
   CHECK(d3d9_sm_next(&p, &i) == 1);
   CHECK(i.opcode == D3D9_SIO_DCL && i.usage == 0 && i.dst.type == D3D9_SMR_INPUT && i.dst.num == 0);
   CHECK(d3d9_sm_next(&p, &i) == 1);
   CHECK(i.opcode == D3D9_SIO_MOV && i.dst.type == D3D9_SMR_OUTPUT && i.dst.mask == 0xF);
   CHECK(i.src[0].type == D3D9_SMR_INPUT && i.src[0].swizzle == 0xE4);
   CHECK(d3d9_sm_next(&p, &i) == 0);
}

static void
test_ps2_texld(void)
{
   static const uint32_t code[] = {
      0xFFFF0200,
      0x0200001F, 0x90000000, 0xA0000800,
      0x03000042, 0x800F0000, 0xB0E40000, 0xA0E40800,
      0x0000FFFF,
   };
   struct d3d9_sm_parser p;
   struct d3d9_sm_insn i;

   CHECK(d3d9_sm_init(&p, code, sizeof(code) / 4));
   CHECK(d3d9_sm_next(&p, &i) == 1);
   CHECK(i.opcode == D3D9_SIO_DCL && i.sampler_type == D3D9_SAMP_2D && i.dst.type == D3D9_SMR_SAMPLER);
   CHECK(d3d9_sm_next(&p, &i) == 1);
   CHECK(i.opcode == D3D9_SIO_TEX && i.nsrc == 2 && i.src[0].type == D3D9_SMR_TEXTURE &&
         i.src[1].type == D3D9_SMR_SAMPLER);
   CHECK(d3d9_sm_next(&p, &i) == 0);
}

static void
test_def_and_relative(void)
{
   static const uint32_t code[] = {
      0xFFFE0200,
      0x05000051, 0xA00F0005, 0x3F800000, 0x00000000, 0x40000000, 0x3F800000,
      0x04000002, 0x800F0000, 0x90E42000, 0xB0E40000, 0x90E40000,
      0x0000FFFF,
   };
   struct d3d9_sm_parser p;
   struct d3d9_sm_insn i;

   CHECK(d3d9_sm_init(&p, code, sizeof(code) / 4));
   CHECK(d3d9_sm_next(&p, &i) == 1);
   CHECK(i.opcode == D3D9_SIO_DEF && i.dst.type == D3D9_SMR_CONST && i.dst.num == 5 && i.def[2] == 0x40000000);
   CHECK(d3d9_sm_next(&p, &i) == 1);
   CHECK(i.opcode == D3D9_SIO_ADD && i.src[0].relative && i.src[0].rel.type == D3D9_SMR_ADDR);
   CHECK(d3d9_sm_next(&p, &i) == 0);
}

static void
test_malformed(void)
{
   static const uint32_t truncated[] = {0xFFFE0300, 0x02000001, 0xE00F0000};
   static const uint32_t bad_version[] = {0x12340300, 0x0000FFFF};
   struct d3d9_sm_parser p;
   struct d3d9_sm_insn i;

   CHECK(!d3d9_sm_init(&p, bad_version, 2));
   CHECK(d3d9_sm_init(&p, truncated, 3));
   CHECK(d3d9_sm_next(&p, &i) == -1);
}

int
main(void)
{
   test_vs3();
   test_ps2_texld();
   test_def_and_relative();
   test_malformed();
   if (failures)
      return 1;
   printf("d3d9_sm_test: OK\n");
   return 0;
}
