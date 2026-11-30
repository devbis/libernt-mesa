/*
 * PROJECT:     LiberNT Mali-450 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     GPU virtual address range allocator for the lima D3DKMT winsys; no OS dependencies
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#include <assert.h>
#include <string.h>

#include "lima_d3dkmt_va.h"

static uint64_t
lima_va_align(uint32_t size)
{
   return ((uint64_t)size + LIMA_VA_PAGE - 1) & ~(uint64_t)(LIMA_VA_PAGE - 1);
}

void
lima_va_init(struct lima_va_heap *heap, uint32_t base, uint32_t limit)
{
   assert(heap);
   assert(!(base % LIMA_VA_PAGE) && !(limit % LIMA_VA_PAGE) && base < limit);

   memset(heap, 0, sizeof(*heap));
   heap->free[0].start = base;
   heap->free[0].end = limit;
   heap->count = 1;
}

uint32_t
lima_va_alloc(struct lima_va_heap *heap, uint32_t size)
{
   uint64_t bytes = lima_va_align(size);

   assert(heap);
   if (!size || bytes > UINT32_MAX)
      return 0;

   for (unsigned i = 0; i < heap->count; i++) {
      struct lima_va_range *range = &heap->free[i];
      uint32_t va;

      if (range->end - range->start < bytes)
         continue;

      va = range->start;
      range->start += (uint32_t)bytes;
      if (range->start == range->end) {
         memmove(range, range + 1, (heap->count - i - 1) * sizeof(*range));
         heap->count--;
      }
      return va;
   }
   return 0;
}

bool
lima_va_free(struct lima_va_heap *heap, uint32_t va, uint32_t size)
{
   uint64_t bytes = lima_va_align(size);
   uint64_t end = va + bytes;
   unsigned i = 0;

   assert(heap);
   if (!size || (va % LIMA_VA_PAGE) || end > UINT32_MAX)
      return false;

   while (i < heap->count && heap->free[i].end <= va)
      i++;

   /* A free range that overlaps the freed one means a double free. */
   if (i < heap->count && heap->free[i].start < end)
      return false;

   if (i > 0 && heap->free[i - 1].end == va) {
      heap->free[i - 1].end = (uint32_t)end;
      if (i < heap->count && heap->free[i].start == end) {
         heap->free[i - 1].end = heap->free[i].end;
         memmove(&heap->free[i], &heap->free[i + 1], (heap->count - i - 1) * sizeof(heap->free[0]));
         heap->count--;
      }
      return true;
   }

   if (i < heap->count && heap->free[i].start == end) {
      heap->free[i].start = va;
      return true;
   }

   if (heap->count == LIMA_VA_MAX_RANGES)
      return false;

   memmove(&heap->free[i + 1], &heap->free[i], (heap->count - i) * sizeof(heap->free[0]));
   heap->free[i].start = va;
   heap->free[i].end = (uint32_t)end;
   heap->count++;
   return true;
}

uint64_t
lima_va_free_bytes(const struct lima_va_heap *heap)
{
   uint64_t total = 0;

   for (unsigned i = 0; i < heap->count; i++)
      total += heap->free[i].end - heap->free[i].start;
   return total;
}
