/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Host test that fixed-function bytecode decodes cleanly
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <stdio.h>
#include <string.h>

#include "../d3d9_ff_gen.h"
#include "../d3d9_sm.h"

static int failures;

static int
decode(const uint32_t *code, size_t n, unsigned type)
{
   struct d3d9_sm_parser p;
   struct d3d9_sm_insn i;
   int r;

   if (!d3d9_sm_init(&p, code, n) || p.type != type)
      return 1;
   while ((r = d3d9_sm_next(&p, &i)) == 1)
      ;
   return r != 0;
}

static void
check(const char *name, const struct d3d9_ff_key *k)
{
   uint32_t code[D3D9_FF_MAX_TOKENS + 64];
   size_t nv = d3d9_ff_gen_vs(k, code);
   int bad = nv > D3D9_FF_MAX_TOKENS || decode(code, nv, D3D9_SM_VERTEX);
   size_t np = d3d9_ff_gen_ps(k, code);

   bad |= np > D3D9_FF_MAX_TOKENS || decode(code, np, D3D9_SM_PIXEL);
   printf("%-24s vs %4zu ps %4zu %s\n", name, nv, np, bad ? "FAIL" : "ok");
   failures += bad;
}

static void
base_stage(struct d3d9_ff_stage *s, unsigned op)
{
   memset(s, 0, sizeof(*s));
   s->colorop = op;
   s->alphaop = 2;
   s->colorarg[0] = 1;
   s->colorarg[1] = 2;
   s->colorarg[2] = 1;
   s->alphaarg[0] = 1;
   s->alphaarg[1] = 2;
   s->alphaarg[2] = 1;
   s->sampler = 2;
}

int
main(void)
{
   struct d3d9_ff_key k;
   char name[48];

   memset(&k, 0, sizeof(k));
   check("empty", &k);
   k.has_color0 = 1;
   check("color0", &k);
   k.rhw = 1;
   check("rhw", &k);

   memset(&k, 0, sizeof(k));
   k.tc_mask = 1;
   base_stage(&k.stage[0], 4);
   check("stage0 modulate", &k);

   for (unsigned op = 2; op <= 26; op++) {
      if (op == 17)
         continue;
      memset(&k, 0, sizeof(k));
      k.has_color0 = 1;
      k.tc_mask = 0xFF;
      base_stage(&k.stage[0], op);
      k.stage[0].alphaop = op;
      k.stage[0].colorarg[0] = 0x32;
      k.stage[0].colorarg[2] = 0x13;
      base_stage(&k.stage[1], op);
      k.stage[1].result_temp = 1;
      snprintf(name, sizeof(name), "op %u", op);
      check(name, &k);
   }

   for (unsigned fog = 1; fog <= 3; fog++) {
      memset(&k, 0, sizeof(k));
      k.has_color0 = 1;
      k.fog_vertex = fog;
      check("fog vertex", &k);
      k.fog_vertex = 0;
      k.fog_table = fog;
      k.range_fog = 1;
      check("fog table range", &k);
      k.rhw = 1;
      check("fog table rhw", &k);
   }

   for (unsigned type = 1; type <= 3; type++) {
      for (unsigned spec = 0; spec < 2; spec++) {
         memset(&k, 0, sizeof(k));
         k.has_normal = 1;
         k.lighting = 1;
         k.specular_enable = k.specular_used = spec;
         k.local_viewer = spec;
         k.num_lights = 1;
         k.light_type[0] = type;
         check("one light", &k);
      }
   }

   memset(&k, 0, sizeof(k));
   k.has_normal = k.has_color0 = k.has_color1 = 1;
   k.tc_mask = 0xFF;
   k.lighting = k.normalize = k.local_viewer = 1;
   k.specular_enable = k.specular_used = 1;
   k.mat_src[1] = 1;
   k.mat_src[2] = 2;
   k.num_lights = 8;
   for (unsigned i = 0; i < 8; i++)
      k.light_type[i] = 2;
   k.fog_vertex = 3;
   for (unsigned s = 0; s < 8; s++) {
      base_stage(&k.stage[s], s == 2 ? 23 : 4 + (s % 3));
      k.stage[s].texcoord_index = s;
      k.stage[s].gen = s % 5;
      k.stage[s].xform_count = s % 5;
      k.stage[s].projected = s & 1;
      k.stage[s].sampler = 2 + s % 3;
   }
   check("worst case", &k);

   printf("failures: %d\n", failures);
   return failures;
}
