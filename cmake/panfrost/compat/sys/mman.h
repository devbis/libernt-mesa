/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     sys/mman.h stand-in: Panfrost on Windows has no file-backed BO mappings
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef PANFROST_COMPAT_SYS_MMAN_H
#define PANFROST_COMPAT_SYS_MMAN_H

#include <stddef.h>
#include <stdint.h>

#define PROT_NONE   0
#define PROT_READ   1
#define PROT_WRITE  2
#define MAP_SHARED  1
#define MAP_PRIVATE 2
#define MAP_FIXED   0x10
#define MAP_FAILED  ((void *)-1)

static inline int
mprotect(void *addr, size_t length, int prot)
{
   (void)addr;
   (void)length;
   (void)prot;
   return 0;
}

#endif
