/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     os_mman.h replacement: Panfrost on Windows has no file-backed BO mappings
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef _OS_MMAN_H_
#define _OS_MMAN_H_

#include <sys/mman.h>

#define os_mmap(addr, length, prot, flags, fd, offset) ((void *)MAP_FAILED)
#define os_munmap(addr, length)                        (0)

#endif
