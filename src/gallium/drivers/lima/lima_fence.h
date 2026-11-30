/*
 * Copyright (c) 2018-2019 Lima Project
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sub license,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial portions
 * of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 *
 */

#ifndef H_LIMA_FENCE
#define H_LIMA_FENCE

#ifdef LIMA_D3DKMT
#include "winsys/lima/d3dkmt/lima_d3dkmt_public.h"
#define lima_sync_close lima_d3dkmt_sync_close
#define lima_sync_dup lima_d3dkmt_sync_dup
#else
#include <unistd.h>
#include "util/os_file.h"
#define lima_sync_close close
#define lima_sync_dup os_dupfd_cloexec
#endif

struct pipe_fence_handle;
struct lima_context;
struct lima_screen;

struct pipe_fence_handle *lima_fence_create(int fd);
void lima_fence_screen_init(struct lima_screen *screen);
void lima_fence_context_init(struct lima_context *ctx);

#endif
