/* ----------------------------------------------------------------------------
Copyright (c) 2018-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/
#pragma once
#ifndef MI_ALLOC_ALLOC_H
#define MI_ALLOC_ALLOC_H

#include "../types.h"
#include "../util/libc.h"
#include "../util/options.h"
#include "page.h"     // mi_page_is_small
#include "../profile/sample-profile.h"

mi_decl_restrict void* _mi_page_malloc_zero(mi_theap_t* theap, mi_page_t* page, size_t size, bool zero) mi_attr_noexcept;                  // called from `_mi_theap_malloc_aligned`
bool                   _mi_page_can_reset_tail(const mi_page_t* page);
void                   _mi_page_reset_tail(const mi_page_t* page, void* p, size_t newsize, size_t usable);
mi_decl_restrict void* _mi_theap_malloc_zero(mi_theap_t* theap, size_t size, bool zero, size_t huge_alignment, mi_page_t** ppage) mi_attr_noexcept;     // called from `_mi_theap_malloc_aligned`
void*                  _mi_theap_realloc_zero(mi_theap_t* theap, void* p, size_t oldsize, size_t newsize, bool zero) mi_attr_noexcept;
bool                   _mi_page_realloc_sample_in_place(mi_theap_t* theap, const mi_page_t* page, void* p, size_t newsize);
void*                  _mi_theap_realloc_large(mi_theap_t** ptheap, void* p, const mi_page_t* page, size_t size, size_t oldsize, size_t newsize, size_t alignment, bool zero, size_t* pusable_size_post) mi_attr_noexcept;
void                   _mi_error_count_size_overflow(size_t count, size_t size);   // sets `errno` to `ENOMEM`

// Safe multiply `count*size` into `total`; return `true` on overflow (and set `errno` to `ENOMEM` as required by POSIX).
// Saturating multiply `count*size` (returns `SIZE_MAX` on overflow).
static inline size_t mi_count_size_saturate(size_t count, size_t size) {
  size_t total;
  return (mi_mul_overflow(count, size, &total) ? SIZE_MAX : total);
}

static inline bool mi_count_size_overflow(size_t count, size_t size, size_t* total) {
  if (count==1) {  // quick check for the case where count is one (common for C++ allocators)
    *total = size;
    return false;
  }
  else if mi_likely(!mi_mul_overflow(count, size, total)) {
    return false;
  }
  else {
    *total = SIZE_MAX;
    _mi_error_count_size_overflow(count, size);
    return true;
  }
}

// Can a reallocation to `newsize` keep a block `p` of `size` usable bytes in `page` in place?
// Only if it fits with at most 12.5% waste, if it is in OS memory (to keep its reserve), or if the new size is huge
// and at least half and we can reset the unused tail (see issue #1488).
#ifndef MI_REALLOC_SHRINK_FACTOR
#define MI_REALLOC_SHRINK_FACTOR 8     // size - (size/MI_REALLOC_SHRINK_FACTOR) is the maximum allowed waste when shrinking
#endif
static inline bool mi_realloc_is_in_place(const mi_page_t* page, const void* p, size_t size, size_t newsize) {
  if mi_likely(newsize > size) return false;                                  // grow
  if mi_unlikely(newsize <= MI_SMALL_SIZE_MAX && !mi_page_ptr_is_small(page,p)) return false;  // keep `mi_free_sized(p,newsize)` valid
  if mi_likely(newsize >= size - (size/MI_REALLOC_SHRINK_FACTOR)) return true; // not too much waste
  if (mi_page_is_os_singleton(page)) return true;                              // keep the reserve (and reset the unused tail)
  return (newsize > MI_LARGE_MAX_OBJ_SIZE && newsize >= size/2 && _mi_page_can_reset_tail(page));  // huge singleton pages
}

// Grow a block with `_mi_theap_realloc_large`? (huge blocks, and blocks in OS memory to keep using their reserve)
static inline bool mi_realloc_can_use_large(const mi_page_t* page, size_t newsize) {
  return (newsize > MI_LARGE_MAX_OBJ_SIZE || mi_page_is_os_singleton(page));
}

// Shrink a block in place; for singleton pages we reset the unused tail.
static inline void mi_realloc_shrink_in_place(const mi_page_t* page, void* p, size_t newsize, size_t size) {
  if mi_unlikely(newsize < size && mi_page_is_singleton(page)) { _mi_page_reset_tail(page, p, newsize, size); }
}

// Sample an in-place reallocation of `p` to `newsize`; returns false if it should be reallocated afresh instead.
// The common case is inlined: a block that is not profiled where no sample is due (never the empty theap as it always samples).
static mi_decl_forceinline bool mi_realloc_sample_in_place(mi_theap_t* theap, const mi_page_t* page, void* p, size_t newsize) {
  #if MI_SAMPLE
  if mi_likely(!mi_page_has_interior_pointers(page) && !mi_theap_should_sample(theap, newsize)) {
    theap->sample_countdown -= newsize;
    return true;
  }
  return _mi_page_realloc_sample_in_place(theap, page, p, newsize);
  #else
  MI_UNUSED(theap); MI_UNUSED(page); MI_UNUSED(p); MI_UNUSED(newsize);
  return true;
  #endif
}

#endif
