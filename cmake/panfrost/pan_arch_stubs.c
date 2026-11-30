/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Empty entry points for GPU architectures that are not compiled in
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include "pan_format.h"
#include "pan_mod.h"
#include "pan_screen.h"
#include "genxml/decode.h"
#include "renderonly/renderonly.h"

#define PAN_ABSENT_ARCH(ver)                                                   \
   const struct pan_blendable_format pan_blendable_formats_v##ver[PIPE_FORMAT_COUNT];  \
   const struct pan_format pan_pipe_format_v##ver[PIPE_FORMAT_COUNT];          \
                                                                               \
   const struct pan_mod_handler *pan_mod_get_handler_v##ver(uint64_t modifier) \
   {                                                                           \
      (void)modifier;                                                          \
      return NULL;                                                             \
   }                                                                           \
                                                                               \
   void panfrost_cmdstream_screen_init_v##ver(struct panfrost_screen *screen)  \
   {                                                                           \
      (void)screen;                                                            \
   }

PAN_ABSENT_ARCH(5)
PAN_ABSENT_ARCH(9)
PAN_ABSENT_ARCH(10)
PAN_ABSENT_ARCH(12)
PAN_ABSENT_ARCH(13)
PAN_ABSENT_ARCH(14)

const struct pan_mod_handler *pan_mod_get_handler_v4(uint64_t modifier)
{
   (void)modifier;
   return NULL;
}

void panfrost_cmdstream_screen_init_v4(struct panfrost_screen *screen)
{
   (void)screen;
}

#define PAN_ABSENT_JM_DECODE(ver)                                              \
   void pandecode_jc_v##ver(struct pandecode_context *ctx, uint64_t jc,        \
                            uint64_t gpu_id)                                   \
   {                                                                           \
      (void)ctx;                                                               \
      (void)jc;                                                                \
      (void)gpu_id;                                                            \
   }                                                                           \
                                                                               \
   void pandecode_abort_on_fault_v##ver(struct pandecode_context *ctx,         \
                                        uint64_t jc)                           \
   {                                                                           \
      (void)ctx;                                                               \
      (void)jc;                                                                \
   }

PAN_ABSENT_JM_DECODE(4)
PAN_ABSENT_JM_DECODE(5)
PAN_ABSENT_JM_DECODE(9)

#define PAN_ABSENT_CSF_DECODE(ver)                                             \
   void pandecode_interpret_cs_v##ver(struct pandecode_context *ctx,           \
                                      uint64_t queue, uint32_t size,           \
                                      uint64_t gpu_id, uint32_t *regs)         \
   {                                                                           \
      (void)ctx;                                                               \
      (void)queue;                                                             \
      (void)size;                                                              \
      (void)gpu_id;                                                            \
      (void)regs;                                                              \
   }                                                                           \
                                                                               \
   void pandecode_cs_binary_v##ver(struct pandecode_context *ctx,              \
                                   uint64_t bin, uint32_t bin_size)            \
   {                                                                           \
      (void)ctx;                                                               \
      (void)bin;                                                               \
      (void)bin_size;                                                          \
   }                                                                           \
                                                                               \
   void pandecode_cs_trace_v##ver(struct pandecode_context *ctx,               \
                                  uint64_t trace, uint32_t trace_size,         \
                                  uint64_t gpu_id)                             \
   {                                                                           \
      (void)ctx;                                                               \
      (void)trace;                                                             \
      (void)trace_size;                                                        \
      (void)gpu_id;                                                            \
   }

PAN_ABSENT_CSF_DECODE(10)
PAN_ABSENT_CSF_DECODE(12)
PAN_ABSENT_CSF_DECODE(13)
PAN_ABSENT_CSF_DECODE(14)

void renderonly_scanout_destroy(struct renderonly_scanout *scanout, struct renderonly *ro)
{
   (void)scanout;
   (void)ro;
}

struct renderonly_scanout *
renderonly_create_gpu_import_for_resource(struct pipe_resource *rsc, struct renderonly *ro,
                                          struct winsys_handle *out_handle)
{
   (void)rsc;
   (void)ro;
   (void)out_handle;
   return NULL;
}

uint8_t pan_raw_format_mask_midgard(enum pipe_format *formats)
{
   (void)formats;
   return 0;
}
