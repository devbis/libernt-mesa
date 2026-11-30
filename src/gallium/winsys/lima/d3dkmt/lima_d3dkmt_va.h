/*
 * PROJECT:     LiberNT Mali-450 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     GPU virtual address range allocator for the lima D3DKMT winsys; no OS dependencies
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef LIMA_D3DKMT_VA_H
#define LIMA_D3DKMT_VA_H

#include <stdbool.h>
#include <stdint.h>

#define LIMA_VA_MAX_RANGES 1024u
#define LIMA_VA_PAGE 4096u

struct lima_va_range {
   uint32_t start;
   uint32_t end;
};

struct lima_va_heap {
   struct lima_va_range free[LIMA_VA_MAX_RANGES];
   unsigned count;
};

/* [base, limit) must be page aligned. */
void lima_va_init(struct lima_va_heap *heap, uint32_t base, uint32_t limit);

/* Returns 0 when no range fits; size is rounded up to a page. */
uint32_t lima_va_alloc(struct lima_va_heap *heap, uint32_t size);

/* Returns false when the range was not allocated by this heap or the free list is full. */
bool lima_va_free(struct lima_va_heap *heap, uint32_t va, uint32_t size);

uint64_t lima_va_free_bytes(const struct lima_va_heap *heap);

#endif
