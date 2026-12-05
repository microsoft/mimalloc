/* ----------------------------------------------------------------------------
Copyright (c) 2018-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE   // for realpath() on Linux
#endif

#include <stdlib.h>                  // malloc, abort, realpath

#include "mimalloc.h"
#include "mimalloc/types.h"
#include "mimalloc/prim/prim-tls.h"   // _mi_prim_thread_id()
#include "mimalloc/util/stats.h"
#include "mimalloc/alloc/alloc.h"
#include "mimalloc/alloc/free.h"
#include "mimalloc/profile/sample-profile.h"

#define MI_IN_ALLOC_C
#include "alloc-override.c"
#include "free.c"
#undef MI_IN_ALLOC_C


// ------------------------------------------------------
// Core allocation functions.
// Every allocation goes through `mi_page_malloc_zero`
// ------------------------------------------------------

#if MI_PADDING
static mi_decl_noinline void mi_page_block_setup_padding(mi_page_t* page, mi_block_t* block, size_t size) mi_attr_noexcept {
  const size_t bsize = mi_page_usable_block_size(page);
  mi_padding_t* const padding = (mi_padding_t*)((uint8_t*)block + bsize);
  const ptrdiff_t delta = ((uint8_t*)padding - (uint8_t*)block - (size - MI_PADDING_SIZE));
  mi_assert_internal(delta >= 0 && bsize >= (size - MI_PADDING_SIZE + delta));
  mi_track_mem_defined(padding,sizeof(mi_padding_t));  // note: re-enable since mi_page_usable_block_size may set noaccess
  padding->canary = mi_ptr_encode_canary(page,block);
  padding->delta  = (uint32_t)(delta);
  #if MI_PADDING_CHECK_BYTES
  if (!mi_page_is_singleton(page)) {
    uint8_t* fill = (uint8_t*)padding - delta;
    const size_t maxpad = (delta > MI_MAX_ALIGN_SIZE ? MI_MAX_ALIGN_SIZE : delta); // set at most N initial padding bytes
    for (size_t i = 0; i < maxpad; i++) { fill[i] = MI_DEBUG_PADDING; }
  }
  #endif
  mi_track_mem_noaccess((uint8_t*)padding - delta, (size_t)delta + sizeof(mi_padding_t));  // so overflows are caught on access
}
#endif

// C++ new handler support
static void* mi_theap_new_handler(mi_theap_t* theap, size_t size);
static mi_decl_noinline void* mi_malloc_generic_new(mi_theap_t* theap, size_t size, size_t zero_huge_alignment, mi_page_t** ppage) {
  void* p = _mi_malloc_generic(theap, size, zero_huge_alignment, ppage);
  if (p == NULL) { return mi_theap_new_handler(theap, size - MI_PADDING_SIZE); }
  return p;
}
#if defined(_MSC_VER) && !defined(__clang__)
// for the msvc compiler to get tail-calls
static mi_decl_noinline void* mi_malloc_generic_msvc(mi_theap_t* theap, size_t size, size_t zero_new_huge_alignment, mi_page_t** ppage) mi_attr_noexcept {
  const bool is_new = ((zero_new_huge_alignment & 2) != 0);
  const size_t zero_huge_alignment = (zero_new_huge_alignment & ~2);
  if (is_new) { return mi_malloc_generic_new(theap, size, zero_huge_alignment, ppage); }
         else { return _mi_malloc_generic(theap, size, zero_huge_alignment, ppage); }
}
#endif

// C++ new calls a new-handler on failure.
#if MI_SAMPLE==2
static mi_decl_noinline mi_decl_restrict void* mi_theap_malloc_sampled_new(mi_theap_t* theap, size_t req_size, bool zero, mi_page_t** ppage);
#endif

// Fast allocation in a page: just pop from the free list.
// Fall back to generic allocation only if the list is empty.
// Note: even though there is a lot of checks etc in the source,
// in release mode the (inlined) routine is about 7 to 10 instructions with a single test.
static void* _mi_page_malloc_corrupted(mi_theap_t* theap, mi_page_t* page, size_t size, bool zero) mi_attr_noexcept;

static mi_decl_forceinline mi_decl_restrict void* mi_page_malloc_zero(mi_theap_t* theap, mi_page_t* page, size_t size, size_t sample_countdown, bool zero, bool is_new, mi_page_t** ppage)
{
  if (page->block_size != 0) { // not the empty theap
    mi_assert_internal(mi_page_block_size(page) >= size);
    mi_assert_internal(mi_is_aligned(mi_page_slice_start(page), MI_PAGE_ALIGN));
    mi_assert_internal(mi_ptr_page(mi_page_start(page))==page);
    mi_assert_internal(mi_page_alloc_count(page) + mi_page_last_used(page) >= mi_page_used(page));
  }

  // check the free list
  mi_block_t* const block = page->free;
  mi_opaque(page);                 // no paired load of `free` and `xused`
  mi_used_t xused = page->xused;
  mi_opaque(xused.used_alloc);     // pre-load the `xused` field before the test
  xused.used_alloc += 0x10001;
  if mi_unlikely(block == NULL) {
    #if defined(_MSC_VER) && !defined(__clang__)
    return mi_malloc_generic_msvc(theap, size, (zero ? 1 : 0) | (is_new ? 2 : 0), ppage);
    #else
    if (is_new) { return mi_malloc_generic_new(theap, size, (zero ? 1 : 0), ppage); }
           else { return _mi_malloc_generic(theap, size, (zero ? 1 : 0), ppage); }
    #endif
  }
  mi_assert_internal(block != NULL && mi_ptr_page(block) == page);
  if (ppage != NULL) { *ppage = page; };

  // pop from the free list
  const mi_encoded_t x = mi_block_link(block);
  bool valid;
  mi_block_t* const next = mi_block_decode(page, block, x, &valid);
  if mi_unlikely(!valid) {
    return _mi_page_malloc_corrupted(theap, page, size, zero);  // as a tail call so the fast path needs no stack frame
  }
  mi_track_mem_undefined(block,sizeof(*block));

  #if MI_SECURE>=1
  if (!zero) mi_atomic_store_relaxed(&block->next, 0);  // don't leak internal data
  #endif

  // update the page free list and used count
  page->free  = next;
  page->xused = xused;

  mi_assert_internal(page->free == NULL || mi_ptr_page(page->free) == page);
  mi_assert_internal(page->block_size < MI_MAX_ALIGN_SIZE || mi_is_aligned(block, MI_MAX_ALIGN_SIZE));

  #if MI_SAMPLE==2
  const size_t req_size = size - MI_PADDING_SIZE;
  mi_assert_internal(theap->sample_countdown == sample_countdown); // we pass it to improve codegen
  mi_assert_internal(theap->sample_countdown >= req_size);
  theap->sample_countdown = sample_countdown - req_size;
  #else
  MI_UNUSED(sample_countdown);
  #endif

  #if MI_STATS>=2
  mi_theap_stat_counter_increase(theap,malloc_requested,size - MI_PADDING_SIZE);
  #endif

  #if MI_DEBUG>3
  if (page->free_is_zero && size > sizeof(*block)) {
    mi_assert_expensive(mi_mem_is_zero(block+1,size - sizeof(*block)));
  }
  #endif

  // allow use of the block internally
  // note: when tracking we need to avoid ever touching the MI_PADDING since
  // that is tracked by valgrind etc. as non-accessible (through the red-zone, see `mimalloc/track.h`)
  const size_t bsize = mi_page_usable_block_size(page);
  mi_track_mem_undefined(block, bsize);

  // track per-block statistics
  mi_assert_internal(mi_page_alloc_count(page) + mi_page_last_used(page) >= mi_page_used(page));

  // in debug mode initialize with 0xD0
  #if (MI_DEBUG>0) && !MI_TRACK_ENABLED && !MI_TSAN
  if mi_likely(!zero && !mi_page_is_singleton(page)) { mi_debug_fill(page, block, MI_DEBUG_UNINIT, bsize); }
  #endif

  // zero the block? note: we need to zero the full block size (issue #63)
  if mi_unlikely(zero) {
    if (!page->free_is_zero) {
      mi_assert_internal(bsize%MI_SIZE_SIZE == 0);
      #if !MI_PADDING
      return mi_ptr_bounded_data(mi_memzero_block(block,bsize), mi_bounds_user_size(size));  // use tail-call
      #else
      mi_memzero_block(block,bsize);
      #endif
    }
    else {
      mi_atomic_store_relaxed(&block->next, 0);
      mi_track_mem_defined(block, bsize);
    }
  }

  // setup padding (must come after zero'ing)
  #if MI_PADDING // && !MI_TRACK_ENABLED
  mi_page_block_setup_padding(page,block,size);
  #endif
  return mi_ptr_bounded_data(block, mi_bounds_user_size(size - MI_PADDING_SIZE));  // bounded to the requested size (see `mi_usable_size`)
}

// extra entries for improved efficiency in `alloc/alloc-aligned.c` (and in `alloc/alloc-generic.c:mi_malloc_generic`.
extern mi_decl_forceinline mi_decl_restrict void* _mi_page_malloc_zero(mi_theap_t* theap, mi_page_t* page, size_t size, bool zero) mi_attr_noexcept {
  return mi_page_malloc_zero(theap, page, size, theap->sample_countdown, zero, false, NULL);
}

// Called when the free list link of the first free block is corrupted: report it,
// truncate the free list after that block, and allocate again.
static mi_decl_noinline mi_decl_cold void* _mi_page_malloc_corrupted(mi_theap_t* theap, mi_page_t* page, size_t size, bool zero) mi_attr_noexcept {
  mi_block_t* const block = page->free;
  _mi_error_block_next_is_corrupted(page, block, mi_block_link(block));
  mi_block_set_next(page, block, NULL);
  return _mi_page_malloc_zero(theap, page, size, zero);
}


// Internal small size allocation; assumes the `theap` is non-NULL.
// This looks up the page directly from a the direct page entries in the theap.
// The size can be in words (as a wsize); we assume this will be inlined for best code for `mi_wmalloc_small` and similar functions.
static mi_decl_forceinline mi_decl_restrict void* mi_theap_nonnull_xmalloc_small_zero(mi_theap_t* theap, size_t xsize, bool is_wsize, bool zero, bool is_new, mi_page_t** ppage)
{
  size_t size = (is_wsize ? xsize * MI_SIZE_SIZE : xsize);
  mi_assert(theap != NULL);
  mi_assert(size <= MI_SMALL_SIZE_MAX);
  #if MI_DEBUG
  mi_assert(mi_theap_matches_thread(theap)); // theaps are thread local
  #endif
  #if (MI_PADDING) // || MI_GUARDED)
  if mi_unlikely(xsize == 0) { xsize = (is_wsize ? 1 : MI_SIZE_SIZE); size += MI_SIZE_SIZE; }
  #endif

  // we only sample if fine-grained sampling is enabled (otherwise we sample in mi_malloc_generic)
  #if MI_SAMPLE==2
  if mi_unlikely(mi_theap_should_sample(theap,size)) {
    if (is_new) { return mi_theap_malloc_sampled_new(theap,size,zero,ppage); }
           else { return _mi_theap_malloc_sampled(theap,size,zero,ppage); }
  }
  #endif

  // get page in constant time
  mi_page_t* page = mi_theap_get_free_small_page(theap, xsize + (is_wsize ? MI_PADDING_WSIZE : MI_PADDING_SIZE), is_wsize);

  // and allocate
  void* const p = mi_page_malloc_zero(theap, page, size + MI_PADDING_SIZE, theap->sample_countdown, zero, is_new, ppage);
  mi_track_malloc(p,size,zero);

  #if MI_DEBUG>3
  if (p != NULL && zero) {
    mi_assert_expensive(mi_mem_is_zero(p, size));
  }
  #endif
  return p;
}

// Internal generic allocation.
// Goes to `alloc/alloc-generic.c:_mi_malloc_generic` which handles large and aligned allocations.
// Every small allocation eventually goes through this generic allocation path if it cannot be satisfied from the small page cache.
static mi_decl_forceinline void* mi_theap_malloc_generic(mi_theap_t* theap, size_t size, bool zero, size_t huge_alignment, mi_page_t** ppage) mi_attr_noexcept
{
  #if !MI_THEAP_INITASNULL
  mi_assert(theap!=NULL);
  #endif
  mi_assert(mi_theap_matches_thread(theap));   // theaps are thread local
  mi_assert((huge_alignment & 1)==0);
  void* const p = _mi_malloc_generic(theap, size + MI_PADDING_SIZE, (zero ? 1 : 0) | huge_alignment, ppage);  // note: size can overflow but it is detected in malloc_generic
  mi_track_malloc(p, size, zero);

  #if MI_DEBUG>3
  if (p != NULL && zero) {
    mi_assert_expensive(mi_mem_is_zero(p, size));
  }
  #endif
  return p;
}

// ------------------------------------------------------------------------
// Small allocations: mi_malloc_small and variants (zalloc, wmalloc, wzalloc)
// ------------------------------------------------------------------------

// internal small allocation where the theap can be NULL on some platforms (Windows and macOS)
static mi_decl_forceinline mi_decl_restrict void* mi_theap_xmalloc_small_zero(mi_theap_t* theap, size_t xsize, bool is_wsize, bool zero, mi_page_t** ppage) mi_attr_noexcept {
  #if !MI_THEAP_INITASNULL
  return mi_theap_nonnull_xmalloc_small_zero(theap, xsize, is_wsize, zero, false, ppage);
  #else
  if (theap!=NULL) {
    return mi_theap_nonnull_xmalloc_small_zero(theap, xsize, is_wsize, zero, false, ppage);
  }
  else {
    return mi_theap_malloc_generic(theap, (is_wsize ? xsize * MI_SIZE_SIZE : xsize), zero, 0, ppage);    // tailcall
  }
  #endif
}

// Allocate a small block from a theap; these routines assume a non-NULL theap.
mi_decl_nodiscard extern inline mi_decl_func_align mi_decl_restrict void* mi_theap_malloc_small(mi_theap_t* theap, size_t size) mi_attr_noexcept {
  mi_assert(theap!=NULL);
  return mi_theap_nonnull_xmalloc_small_zero(theap, size, false, false, false, NULL);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_theap_wmalloc_small(mi_theap_t* theap, size_t wsize) mi_attr_noexcept {
  mi_assert(theap!=NULL);
  return mi_theap_nonnull_xmalloc_small_zero(theap, wsize, true, false, false, NULL);
}

mi_decl_nodiscard extern mi_decl_func_align inline mi_decl_restrict void* mi_theap_zalloc_small(mi_theap_t* theap, size_t size) mi_attr_noexcept {
  mi_assert(theap!=NULL);
  return mi_theap_nonnull_xmalloc_small_zero(theap, size, false, true, false, NULL);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_theap_wzalloc_small(mi_theap_t* theap, size_t wsize) mi_attr_noexcept {
  mi_assert(theap!=NULL);
  return mi_theap_nonnull_xmalloc_small_zero(theap, wsize, true, true, false, NULL);
}

// Regular small allocation functions that use the default theap.
mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_malloc_small(size_t size) mi_attr_noexcept {
  return mi_theap_xmalloc_small_zero(_mi_theap_default(), size, false, false, NULL);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_zalloc_small(size_t size) mi_attr_noexcept {
  return mi_theap_xmalloc_small_zero(_mi_theap_default(), size, false, true, NULL);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_wmalloc_small(size_t wsize) mi_attr_noexcept {
  return mi_theap_xmalloc_small_zero(_mi_theap_default(), wsize, true, false, NULL );
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_wzalloc_small(size_t wsize) mi_attr_noexcept {
  return mi_theap_xmalloc_small_zero(_mi_theap_default(), wsize, true, true, NULL);
}


mi_decl_nodiscard static mi_decl_noinline mi_decl_restrict void* mi_heap_init_malloc_small(mi_heap_t* heap, size_t size) mi_attr_noexcept {
  return mi_theap_malloc_small(_mi_heap_theap_get_or_init(heap), size);
}
mi_decl_nodiscard mi_decl_restrict void* mi_heap_malloc_small(mi_heap_t* heap, size_t size) mi_attr_noexcept {
  // we could also use: mi_theap_malloc_small_zero_nonnull(_mi_heap_theap(theap), size, false, NULL); }
  // but the following prevents using a stack frame. We use this to optimize some select functions only.
  mi_theap_t* const theap = _mi_heap_theap_cached(heap);
  if mi_likely(theap!=NULL) { return mi_theap_malloc_small(theap, size); }
                       else { return mi_heap_init_malloc_small(heap, size); }
}

mi_decl_nodiscard static mi_decl_noinline mi_decl_restrict void* mi_heap_init_zalloc_small(mi_heap_t* heap, size_t size) mi_attr_noexcept {
  return mi_theap_zalloc_small(_mi_heap_theap_get_or_init(heap), size);
}
mi_decl_nodiscard mi_decl_restrict void* mi_heap_zalloc_small(mi_heap_t* heap, size_t size) mi_attr_noexcept {
  // optimize: return mi_theap_malloc_small_zero_nonnull(_mi_heap_theap(heap), size, true, NULL);
  mi_theap_t* const theap = _mi_heap_theap_cached(heap);
  if mi_likely(theap!=NULL) { return mi_theap_zalloc_small(theap, size); }
                       else { return mi_heap_init_zalloc_small(heap, size); }
}


// ------------------------------------------------------------------------------
// Main allocation functions: mi_malloc and variants (zalloc, wmalloc, wzalloc)
// ------------------------------------------------------------------------------

mi_decl_nodiscard static mi_decl_forceinline mi_decl_restrict void* mi_theap_nonnull_malloc_zero(mi_theap_t* theap, size_t size, bool zero, size_t huge_alignment, mi_page_t** ppage) mi_attr_noexcept {
  mi_assert(theap!=NULL);
  // fast path for small objects
  if mi_likely(size <= MI_SMALL_SIZE_MAX) {
    mi_assert_internal(huge_alignment == 0);
    return mi_theap_nonnull_xmalloc_small_zero(theap, size, false, zero, false, ppage);
  }
  else {
    return mi_theap_malloc_generic(theap, size, zero, huge_alignment, ppage);
  }
}

mi_decl_nodiscard extern mi_decl_forceinline mi_decl_restrict void* _mi_theap_malloc_zero(mi_theap_t* theap, size_t size, bool zero, size_t huge_alignment, mi_page_t** ppage) mi_attr_noexcept {
  // fast path for small objects
  #if MI_THEAP_INITASNULL
  if mi_likely(theap!=NULL && size <= MI_SMALL_SIZE_MAX)
  #else
  if mi_likely(size <= MI_SMALL_SIZE_MAX)
  #endif
  {
    mi_assert_internal(huge_alignment == 0);
    return mi_theap_nonnull_xmalloc_small_zero(theap, size, false, zero, false, ppage);
  }
  else {
    return mi_theap_malloc_generic(theap, size, zero, huge_alignment, ppage);
  }
}

mi_decl_nodiscard static inline mi_decl_restrict void* mi_theap_nonnull_malloc(mi_theap_t* theap, size_t size) mi_attr_noexcept {
  mi_assert(theap!=NULL);
  return mi_theap_nonnull_malloc_zero(theap, size, false, 0, NULL);
}

mi_decl_nodiscard static inline mi_decl_restrict void* mi_theap_nonnull_zalloc(mi_theap_t* theap, size_t size) mi_attr_noexcept {
  mi_assert(theap!=NULL);
  return mi_theap_nonnull_malloc_zero(theap, size, true, 0, NULL);
}

// Main allocation functions
// (note: to reduce variants, we only use nonnull theap variants for small allocations)

mi_decl_nodiscard extern inline mi_decl_func_align mi_decl_restrict void* mi_theap_malloc(mi_theap_t* theap, size_t size) mi_attr_noexcept {
  return _mi_theap_malloc_zero(theap, size, false, 0, NULL);
}

mi_decl_nodiscard extern inline mi_decl_func_align mi_decl_restrict void* mi_theap_zalloc(mi_theap_t* theap, size_t size) mi_attr_noexcept {
  return _mi_theap_malloc_zero(theap, size, true, 0, NULL);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_malloc(size_t size) mi_attr_noexcept {
  return mi_theap_malloc(_mi_theap_default(), size);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_zalloc(size_t size) mi_attr_noexcept {
  return mi_theap_zalloc(_mi_theap_default(), size);
}

mi_decl_nodiscard static mi_decl_noinline mi_decl_restrict void* mi_heap_init_malloc(mi_heap_t* heap, size_t size) mi_attr_noexcept {
  return mi_theap_nonnull_malloc(_mi_heap_theap_get_or_init(heap), size);
}
mi_decl_nodiscard mi_decl_restrict void* mi_heap_malloc(mi_heap_t* heap, size_t size) mi_attr_noexcept {
  // return mi_theap_malloc_zero_nonnull(_mi_heap_theap(heap), size, false, 0, NULL);
  mi_theap_t* const theap = _mi_heap_theap_cached(heap);
  if mi_likely(theap!=NULL) { return mi_theap_nonnull_malloc(theap, size); }
                       else { return mi_heap_init_malloc(heap, size); }

}

mi_decl_nodiscard static mi_decl_noinline mi_decl_restrict void* mi_heap_init_zalloc(mi_heap_t* heap, size_t size) mi_attr_noexcept {
  return mi_theap_nonnull_zalloc(_mi_heap_theap_get_or_init(heap), size);
}
mi_decl_nodiscard mi_decl_restrict void* mi_heap_zalloc(mi_heap_t* heap, size_t size) mi_attr_noexcept {
  // optimize: return mi_theap_malloc_zero_nonnull(_mi_heap_theap(heap), size, true, 0, NULL);
  mi_theap_t* const theap = _mi_heap_theap_cached(heap);
  if mi_likely(theap!=NULL) { return mi_theap_nonnull_zalloc(theap, size); }
                       else { return mi_heap_init_zalloc(heap, size); }
}

// ----------------------------------------------------------
// mi_calloc variants
// ----------------------------------------------------------

// Called from `mi_count_size_overflow` on overflow
mi_decl_cold mi_decl_noinline void _mi_error_count_size_overflow(size_t count, size_t size) {
  #if MI_DEBUG > 0
  _mi_error_message(EOVERFLOW, "allocation request is too large (%zu * %zu bytes)\n", count, size);
  #else
  MI_UNUSED(count); MI_UNUSED(size);
  #endif
  errno = ENOMEM;
}

mi_decl_nodiscard extern inline mi_decl_func_align mi_decl_restrict void* mi_theap_calloc(mi_theap_t* theap, size_t count, size_t size) mi_attr_noexcept {
  // note: we don't use `mi_count_size_overflow` here as its error call prevents inlining into `mi_calloc`;
  // instead, on overflow we allocate `SIZE_MAX` bytes which fails in the generic path (and sets `errno`)
  size_t total = size;
  if mi_unlikely(count!=1 && mi_mul_overflow(count,size,&total)) { total = SIZE_MAX; }
  return mi_theap_zalloc(theap,total);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_calloc(size_t count, size_t size) mi_attr_noexcept {
  return mi_theap_calloc(_mi_theap_default(), count, size);
}

mi_decl_nodiscard mi_decl_restrict void* mi_heap_calloc(mi_heap_t* heap, size_t count, size_t size) mi_attr_noexcept {
  return mi_theap_calloc(_mi_heap_theap(heap), count, size);
}

// ----------------------------------------------------------
// Usable block sizes
// ----------------------------------------------------------

// Return usable size (equal to `mi_usable_size(p)`)
static inline void* mi_block_usable_size( void* p, const mi_page_t* page, size_t size, size_t* pusable_size ) {
  MI_UNUSED(page); MI_UNUSED(size);
  if mi_likely(p!=NULL && pusable_size!=NULL) {
    mi_assert_internal(page == mi_ptr_page(p));
    #if MI_GUARDED
    if mi_unlikely(mi_page_has_interior_pointers(page)) { *pusable_size = _mi_page_usable_size(page,p); return p; }  // guarded blocks are at an offset
    #endif
    #if MI_CHERI
    *pusable_size = _mi_page_usable_size(page,p);      // limited by the capability bounds
    #elif MI_PADDING
    *pusable_size = (size==0 ? MI_SIZE_SIZE : size);   // padding makes the usable size byte-precise (and size 0 is bumped)
    #else
    *pusable_size = mi_page_block_size(page);          // never an interior pointer
    #endif
    mi_assert_internal(*pusable_size == mi_usable_size(p));
  }
  return p;
}

static mi_decl_noinline mi_decl_restrict void* mi_theap_umalloc_zero_generic(mi_theap_t* theap, size_t size, bool zero, size_t* pusable_size) mi_attr_noexcept {
  mi_page_t* page = NULL;
  void* const p = _mi_theap_malloc_zero(theap, size, zero, 0, &page);
  return mi_block_usable_size(p,page,size,pusable_size);
}

// Allocate and return the usable size. If a small page has a free block, we know the usable
// size before allocating, which lets the allocation be a tail call (so no stack frame is needed).
static mi_decl_forceinline mi_decl_restrict void* mi_theap_umalloc_zero(mi_theap_t* theap, size_t size, bool zero, size_t* pusable_size) mi_attr_noexcept {
  #if !MI_PADDING && !MI_GUARDED && !MI_CHERI && MI_SAMPLE<2
  #if MI_THEAP_INITASNULL
  if mi_likely(theap!=NULL && size <= MI_SMALL_SIZE_MAX && pusable_size!=NULL)
  #else
  if mi_likely(size <= MI_SMALL_SIZE_MAX && pusable_size!=NULL)
  #endif
  {
    mi_page_t* const page = mi_theap_get_free_small_page(theap, size, false);
    if mi_likely(page->free != NULL) {
      *pusable_size = mi_page_block_size(page);
      void* p = mi_theap_nonnull_xmalloc_small_zero(theap, size, false, zero, false, NULL);
      mi_assert_internal(*pusable_size == mi_usable_size(p));
      return p;
    }
  }
  #endif
  return mi_theap_umalloc_zero_generic(theap, size, zero, pusable_size);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_umalloc_small(size_t size, size_t* pusable_size) mi_attr_noexcept {
  return mi_theap_umalloc_zero(_mi_theap_default(), size, false, pusable_size);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_uzalloc_small(size_t size, size_t* pusable_size) mi_attr_noexcept {
  return mi_theap_umalloc_zero(_mi_theap_default(), size, true, pusable_size);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_umalloc(size_t size, size_t* pusable_size) mi_attr_noexcept {
  return mi_theap_umalloc_zero(_mi_theap_default(), size, false, pusable_size);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_uzalloc(size_t size, size_t* pusable_size) mi_attr_noexcept {
  return mi_theap_umalloc_zero(_mi_theap_default(), size, true, pusable_size);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_ucalloc(size_t count, size_t size, size_t* pusable_size) mi_attr_noexcept {
  size_t total;
  if (mi_count_size_overflow(count,size,&total)) return NULL;
  return mi_uzalloc(total, pusable_size);
}

// ----------------------------------------------------------
// Uninitialized `calloc`
// ----------------------------------------------------------

mi_decl_nodiscard mi_decl_restrict void* mi_mallocn(size_t count, size_t size) mi_attr_noexcept {
  size_t total;
  if (mi_count_size_overflow(count, size, &total)) return NULL;
  return mi_malloc(total);
}

mi_decl_nodiscard mi_decl_restrict void* mi_heap_mallocn(mi_heap_t* heap, size_t count, size_t size) mi_attr_noexcept {
  size_t total;
  if (mi_count_size_overflow(count, size, &total)) return NULL;
  return mi_heap_malloc(heap, total);
}

// ----------------------------------------------------------
// Reallocation
// ----------------------------------------------------------

// Expand (or shrink) in place (or fail)
void* mi_expand(void* p, size_t newsize) mi_attr_noexcept {
  #if MI_PADDING
  // we do not shrink/expand with padding enabled
  MI_UNUSED(p); MI_UNUSED(newsize);
  return NULL;
  #else
  if (p == NULL) return NULL;
  const mi_page_t* const page = mi_ptr_page_validate(p,"mi_expand");
  const size_t size = _mi_page_usable_size(page,p);
  if (newsize > size) return NULL;
  return mi_ptr_bounded(p, mi_bounds_user_size(newsize)); // it fits
  #endif
}

// Can we reset the unused tail of a block in `page` when shrinking in place? Only for singleton pages, and not
// for pinned memory, memory tagged pages (as the OS may lose the tags of the reset part), if the OS cannot reset,
// or if purging is disabled.
bool _mi_page_can_reset_tail(const mi_page_t* page) {
  return (mi_page_is_singleton(page) && !page->memid.is_pinned && !mi_page_is_memtag(page) && _mi_os_has_reset() &&
          mi_option_get(mi_option_purge_delay) >= 0);
}

// Reset the OS pages of the unused tail of a block that is shrunk in place to release the memory.
// The tail stays accessible since the usable size is unchanged; any padding or guard page comes after the usable
// size and is never touched.
void _mi_page_reset_tail(const mi_page_t* page, void* p, size_t newsize, size_t usable) {
  mi_assert_internal(newsize <= usable);
  if (usable - newsize < _mi_os_page_size() || !_mi_page_can_reset_tail(page)) return;
  _mi_os_reset(mi_page_subproc(page), (uint8_t*)p + newsize, usable - newsize, true);  // eager as it can be large; aligns inward to whole OS pages
}

// ----------------------------------------------------------
// Extendable blocks
// ----------------------------------------------------------

// Default growth factor of the reserved area of an extendable block
#ifndef MI_RESERVE_FACTOR
#define MI_RESERVE_FACTOR  2
#endif

// The reserved size of an extendable block for `reserve_size` bytes (including padding, as the requested block size)
static size_t mi_reserve_size_padded(size_t reserve_size) {
  return (reserve_size > MI_MAX_ALLOC_SIZE ? MI_MAX_ALLOC_SIZE : reserve_size) + MI_PADDING_SIZE;
}

// A good reserved size (including padding) for an extendable block that grows to `size` bytes
static size_t mi_good_reserve_size(size_t size) {
  return mi_reserve_size_padded(size > MI_MAX_ALLOC_SIZE / MI_RESERVE_FACTOR ? MI_MAX_ALLOC_SIZE : MI_RESERVE_FACTOR * size);
}

// Allocate an extendable block if a reserve is supported, and otherwise just a regular block.
static void* mi_theap_malloc_reserve(mi_theap_t* theap, size_t size, size_t reserve_size, bool zero, mi_page_t** ppage) mi_attr_noexcept {
  if (reserve_size > size) {
    mi_theap_t* const itheap = _mi_theap_init_for_alloc(theap);
    if (itheap != NULL) {
      theap = itheap;
      if (_mi_arenas_can_alloc_extendable(theap)) {
        const mi_singleton_req_t req = { mi_reserve_size_padded(reserve_size), SIZE_MAX };
        void* const p = _mi_theap_malloc_extendable(theap, size, zero, &req, ppage); // will do an OS singleton allocation (since req!=NULL)
        if (p!=NULL) {
          return p;
        }
        _mi_warning_message("unable to reserve memory for an extendable block; fall back to a regular allocation (size: %zu, reserve size: %zu)\n", size, reserve_size);
      }
    }
  }
  return _mi_theap_malloc_zero(theap, size, zero, 0, ppage);
}

mi_decl_nodiscard mi_decl_restrict void* mi_heap_malloc_reserve(mi_heap_t* heap, size_t size, size_t reserve_size) mi_attr_noexcept {
  return mi_theap_malloc_reserve(_mi_heap_theap(heap), size, reserve_size, false, NULL);
}

mi_decl_nodiscard mi_decl_restrict void* mi_heap_zalloc_reserve(mi_heap_t* heap, size_t size, size_t reserve_size) mi_attr_noexcept {
  return mi_theap_malloc_reserve(_mi_heap_theap(heap), size, reserve_size, true, NULL);
}

mi_decl_nodiscard mi_decl_restrict void* mi_malloc_reserve(size_t size, size_t reserve_size) mi_attr_noexcept {
  return mi_theap_malloc_reserve(_mi_theap_default(), size, reserve_size, false, NULL);
}

mi_decl_nodiscard mi_decl_restrict void* mi_zalloc_reserve(size_t size, size_t reserve_size) mi_attr_noexcept {
  return mi_theap_malloc_reserve(_mi_theap_default(), size, reserve_size, true, NULL);
}


// ----------------------------------------------------------
// Sampling of reallocations
// ----------------------------------------------------------

// For profiling, a reallocation is a free followed by an allocation of the new size. A reallocated block is sampled
// again in place (reusing its profile header if it is profiled), except that a block without a header is reallocated
// afresh if a due profile sample needs one; blocks in OS memory defer such sample to the next allocation instead (to
// keep extending in place or by remapping). A due guarded sample is always deferred to the next allocation.
// The countdown is only meaningful if sampling is enabled.
static bool mi_realloc_should_sample_afresh(mi_theap_t* theap, const mi_page_t* page, size_t newsize) {
  #if MI_SAMPLE
  return (theap->sample_rate != 0 && mi_theap_should_sample(theap, newsize) && !mi_page_is_os_singleton(page) &&
          _mi_theap_profile_header_is_due(theap, newsize));
  #else
  MI_UNUSED(theap); MI_UNUSED(page); MI_UNUSED(newsize);
  return false;
  #endif
}

// Sample a reallocated block `p` of `newsize` bytes in place (where `block` is its profiled block, or NULL if not profiled)
static void mi_realloc_sample(mi_theap_t* theap, mi_block_t* block, void* p, size_t newsize) {
  #if MI_SAMPLE
  _mi_theap_profile_resample(theap, block, p, newsize);
  #else
  MI_UNUSED(theap); MI_UNUSED(block); MI_UNUSED(p); MI_UNUSED(newsize);
  #endif
}

// Sample an in-place reallocation of `p` to `newsize` (see `mi_realloc_sample_in_place`).
mi_decl_noinline bool _mi_page_realloc_sample_in_place(mi_theap_t* theap, const mi_page_t* page, void* p, size_t newsize) {
  mi_block_t* pblock = NULL;
  if mi_unlikely(mi_page_has_interior_pointers(page)) {
    mi_block_t* const block = _mi_page_ptr_unalign(page, p);
    if mi_unlikely(mi_block_ptr_is_profiled(block, p)) {
      _mi_page_profile_on_free(page, block, p);
      pblock = block;
    }
  }
  if (pblock == NULL && mi_realloc_should_sample_afresh(theap, page, newsize)) return false;
  mi_realloc_sample(theap, pblock, p, newsize);
  return true;
}

// ----------------------------------------------------------
// Reallocate large blocks (using mremap or extend in place)
// ----------------------------------------------------------

// Grow a block to `newsize` in (extendable) OS memory? Blocks in OS memory stay there; arena blocks from the remap threshold.
static bool mi_realloc_can_use_os_extend(const mi_page_t* page, size_t newsize) {
  if (mi_page_is_os_singleton(page)) return true;
  const size_t threshold = mi_option_get_size(mi_option_remap_threshold);
  return (threshold > 0 && newsize >= threshold);
}

// Move a block by remapping its OS pages instead of copying? Arena blocks only from half the threshold
// as their arena range is refilled with fresh pages that are faulted in again later.
static bool mi_realloc_can_use_move(const mi_page_t* page, size_t copy_size) {
  if (!_mi_arenas_page_can_remap(page)) return false;
  if (mi_page_is_os_singleton(page)) return true;
  const size_t threshold = mi_option_get_size(mi_option_remap_threshold);
  return (threshold > 0 && copy_size >= threshold/2);
}

// Extend the block of a singleton page in place: in its reserved OS area, or in its arena below the remap threshold.
static bool mi_theap_try_page_extend(mi_page_t* page, mi_block_t* block, void* p, size_t size, size_t oldsize, size_t newsize, bool zero) {
  MI_UNUSED(size);
  if (!mi_page_is_os_singleton(page) && mi_realloc_can_use_os_extend(page, newsize)) return false;  // an arena block moves to OS memory
  const size_t ofs = mi_addr(p) - mi_addr(block);
  if (!_mi_arenas_page_extend(page, _mi_os_good_alloc_size(ofs + newsize + MI_PADDING_SIZE), mi_good_reserve_size(ofs + newsize))) return false;
  #if MI_PADDING
  mi_page_block_setup_padding(page, block, ofs + newsize + MI_PADDING_SIZE);
  #endif
  const size_t usable = _mi_page_usable_size(page, p);
  mi_track_resize(p, size, usable);
  if (zero) { mi_memzero((uint8_t*)p + oldsize, usable - oldsize); }
  return true;
}

// Move the block of a singleton page to a fresh block (extendable OS memory from the remap threshold) by remapping the
// OS pages if possible (or copying), and free the old page. The `prefix` bytes in front of `p` (a profile header) move
// along. The fresh block keeps the offset of `p` within a slice if it moves or is aligned (as pages are slice aligned).
// Returns NULL if out of memory or if `p` modulo `alignment` is not kept.
static void* mi_theap_try_move(mi_theap_t* theap, mi_page_t* page, void* p, size_t prefix, size_t oldsize, size_t newsize, size_t alignment, bool zero, mi_page_t** newpage) {
  if (alignment > MI_ARENA_SLICE_SIZE) return NULL;
  uint8_t* const src = (uint8_t*)p - prefix;
  const size_t copy_size = prefix + oldsize;
  const bool use_os = mi_realloc_can_use_os_extend(page, newsize);
  const bool move   = mi_realloc_can_use_move(page, oldsize);
  const mi_singleton_req_t req = { (use_os ? mi_good_reserve_size(prefix + newsize) : 0), (move || alignment > 1 ? mi_addr(src) & (MI_ARENA_SLICE_SIZE - 1) : SIZE_MAX) };
  uint8_t* const dst = (uint8_t*)_mi_malloc_generic_no_sample(theap, prefix + newsize + MI_PADDING_SIZE, zero, &req, newpage);
  if (dst == NULL) return NULL;
  void* const newp = mi_ptr_bounded(dst + prefix, mi_bounds_user_size(newsize));
  if (!mi_is_same_offset(newp, p, alignment)) {  // the offset modulo `alignment` could not be kept
    mi_free(dst);
    return NULL;
  }
  if (prefix > 0) { mi_page_set_has_interior_pointers(*newpage, true); }
  mi_track_mem_defined(src, copy_size);
  if (move && _mi_arenas_page_can_remap(*newpage) && mi_is_same_offset(dst, src, _mi_os_page_size())) {  // the same OS page offset
    _mi_os_move(dst, src, copy_size, page->memid.memkind == MI_MEM_ARENA);  // arena pages are refilled
    _mi_page_free_singleton(page);  // free without accessing the (moved) block contents
  }
  else {
    mi_memcpy(dst, src, copy_size);
    mi_free(p);
  }
  return newp;
}

// Grow the block of a singleton page: extend it in place if it can, or otherwise move it to a fresh block.
// The result keeps the address of `p` modulo `alignment` (so it stays aligned if `p` is). Returns NULL if not
// applicable (or out of memory) in which case `p` is still valid.
// `*ptheap` is initialized (as a thread may realloc before it allocates) and should be used for a fallback allocation.
mi_decl_noinline void* _mi_theap_realloc_large(mi_theap_t** ptheap, void* p, const mi_page_t* cpage, size_t size, size_t oldsize, size_t newsize, size_t alignment, bool zero, size_t* pusable_size_post) mi_attr_noexcept {
  mi_assert_internal(p != NULL && newsize > size && oldsize <= size && mi_realloc_can_use_large(cpage, newsize) && mi_is_power_of_two(alignment));
  if (newsize > MI_MAX_ALLOC_SIZE || !mi_page_is_singleton(cpage)) return NULL;  // only the block of a singleton page can be extended or moved
  mi_theap_t* const theap = _mi_theap_init_for_alloc(*ptheap);
  if (theap == NULL) return NULL;
  *ptheap = theap;
  // any thread can extend or move the block of a singleton page (as the caller owns its only block); `p` can point
  // into the block at an offset (aligned or profiled). Guarded blocks are reallocated afresh, and so are others if
  // a due profile sample needs a profile header (see `mi_realloc_should_sample_afresh`); profiled blocks keep their
  // profile header (in front of `p`) and are sampled again.
  mi_page_t* const page   = (mi_page_t*)cpage;
  mi_block_t* const block = _mi_page_ptr_unalign(page, p);
  mi_assert_internal(mi_addr(block) == mi_addr(mi_page_start(page)));
  const bool profiled = mi_block_ptr_is_profiled(block, p);
  if (mi_block_ptr_is_guarded(block, p) || (!profiled && mi_realloc_should_sample_afresh(theap, page, newsize))) return NULL;
  if (!_mi_page_singleton_acquire(theap, page)) return NULL;
  if (profiled) { _mi_page_profile_on_free(page, block, p); }  // the new size is sampled again below
  const size_t prefix = (profiled ? mi_addr(p) - mi_addr(block) : 0);
  void* newp = NULL;
  mi_page_t* newpage = page;
  if (mi_theap_try_page_extend(page, block, p, size, oldsize, newsize, zero)) {
    newp = p;
  }
  else {
    newp = mi_theap_try_move(theap, page, p, prefix, oldsize, newsize, alignment, zero, &newpage);
  }
  if (newp != NULL) {
    mi_realloc_sample(theap, (profiled ? (mi_block_t*)mi_page_start(newpage) : NULL), newp, newsize);
    if (pusable_size_post != NULL) { *pusable_size_post = _mi_page_usable_size(newpage, newp); }
  }
  if (newp == p || newp == NULL) { _mi_page_singleton_release(page); }  // (unless the old page was freed)
  return newp;
}

// ----------------------------------------------------------
// Reallocation
// ----------------------------------------------------------

static mi_decl_forceinline void* mi_theap_realloc_zero_ex(mi_theap_t* theap, void* p, size_t oldsize, size_t newsize, bool zero, size_t* pusable_size_pre, size_t* pusable_size_post) mi_attr_noexcept {
  // if p == NULL then behave as malloc.
  // else if size == 0 then reallocate to a zero-sized block (and don't return NULL, just as mi_malloc(0)).
  // (this means that returning NULL always indicates an error, and `p` will not have been freed in that case.)
  // `oldsize` is clamped to the usable size; we copy up to `min(oldsize,newsize)` and zero from there up to the usable size.
  const mi_page_t* page;
  size_t size;
  if (p==NULL) {
    page = NULL;
    size = 0;
    if (pusable_size_pre!=NULL) { *pusable_size_pre = 0; }
  }
  else {
    page = mi_ptr_page_validate(p,"mi_realloc");
    if mi_unlikely(page==NULL) {  // invalid pointer
      if (pusable_size_pre!=NULL) { *pusable_size_pre = 0; }
      if (pusable_size_post!=NULL) { *pusable_size_post = 0; }
      return NULL;
    }
    size = _mi_page_usable_size(page,p);
    if (pusable_size_pre!=NULL) { *pusable_size_pre = size; }
  }
  if (oldsize > size) { oldsize = size; }
  // check if we can reuse the existing block
  if mi_unlikely(newsize>0 && mi_realloc_is_in_place(page,p,size,newsize)) { // note: newsize must be > 0 or otherwise we return NULL for realloc(NULL,0)
    mi_assert_internal(page!=NULL); // note: page!=NULL (since if p==NULL, we have size=0 and size>=newsize>0
    #if MI_THEAP_INITASNULL
    if (theap!=NULL)
    #endif
    {
      if (mi_page_heap(page)==mi_theap_heap_peek(theap) && mi_realloc_sample_in_place(theap,page,p,newsize)) {  // and within the same heap (and sampled in place)
        mi_assert_internal(p!=NULL);
        // todo: do not track as the usable size is still the same in the free; adjust potential padding?
        // mi_track_resize(p,size,newsize)
        // if (newsize < size) { mi_track_mem_noaccess((uint8_t*)p + newsize, size - newsize); }
        if (zero && newsize > oldsize) { mi_memzero((uint8_t*)p + oldsize, size - oldsize); }
        mi_realloc_shrink_in_place(page, p, newsize, size);
        void* const q = mi_ptr_bounded(p, mi_bounds_user_size(newsize));
        if (pusable_size_post!=NULL) { *pusable_size_post = _mi_page_usable_size(page,q); }
        return q;
      }
    }
  }
  // grow large blocks in place or using extendable memory
  if (page != NULL && newsize > size && mi_realloc_can_use_large(page, newsize)) {
    void* const q = _mi_theap_realloc_large(&theap, p, page, size, oldsize, newsize, 1, zero, pusable_size_post);
    if (q != NULL) return q;
  }
  // note: we don't zero allocate upfront so we only zero initialize the expanded part
  mi_page_t* newpage; // use block_size for zero-ing, issue #763
  void* const newp = _mi_theap_malloc_zero(theap,newsize,false /* no zero */,0,&newpage);
  if mi_likely(newp != NULL) {
    const size_t copy_size = (newsize > oldsize ? oldsize : newsize);
    const size_t usable = _mi_page_usable_size(newpage,newp);
    mi_assert_internal(usable >= newsize);
    if (pusable_size_post!=NULL) { *pusable_size_post = usable; }
    if (zero && usable > copy_size) {
      mi_memzero((uint8_t*)newp + copy_size, usable - copy_size);
    }
    else if (newsize == 0) {
      ((uint8_t*)newp)[0] = 0; // work around for applications that expect zero-reallocation to be zero initialized (issue #725)
    }
    if mi_likely(p != NULL) {
      mi_track_mem_defined(p,copy_size);  // _mi_useable_size may be too large for byte precise memory tracking..
      mi_memcpy(newp, p, copy_size);  // `p` may be unaligned if allocated with an offset (`mi_malloc_aligned_at`)
      mi_free(p); // only free the original pointer if successful
    }
  }
  return newp;
}

void* _mi_theap_realloc_zero(mi_theap_t* theap, void* p, size_t oldsize, size_t newsize, bool zero) mi_attr_noexcept {
  return mi_theap_realloc_zero_ex(theap,p,oldsize,newsize,zero,NULL,NULL);
}

// for theap_realloc/rezalloc we allow theap==NULL to reduce variants
mi_decl_nodiscard mi_decl_func_align void* mi_theap_realloc(mi_theap_t* theap, void* p, size_t newsize) mi_attr_noexcept {
  if (p==NULL) {
    return mi_theap_malloc(theap,newsize);
  }
  else {
    return _mi_theap_realloc_zero(theap, p, SIZE_MAX, newsize, false);
  }
}

mi_decl_nodiscard void* mi_theap_rezalloc_sized(mi_theap_t* theap, void* p, size_t oldsize, size_t newsize) mi_attr_noexcept {
  if (p==NULL) {
    return mi_theap_zalloc(theap,newsize);
  }
  else {
    return _mi_theap_realloc_zero(theap, p, oldsize, newsize, true);
  }
}

static void* mi_theap_recalloc_sized(mi_theap_t* theap, void* p, size_t oldcount, size_t newcount, size_t size) mi_attr_noexcept {
  size_t total;
  if (mi_count_size_overflow(newcount, size, &total)) return NULL;
  return mi_theap_rezalloc_sized(theap, p, mi_count_size_saturate(oldcount, size), total);
}

mi_decl_nodiscard mi_decl_func_align void* mi_realloc(void* p, size_t newsize) mi_attr_noexcept {
  return mi_theap_realloc(_mi_theap_default(),p,newsize);
}

mi_decl_nodiscard void* mi_reallocn(void* p, size_t count, size_t size) mi_attr_noexcept {
  size_t total;
  if (mi_count_size_overflow(count, size, &total)) return NULL;
  return mi_theap_realloc(_mi_theap_default(),p,total);
}

mi_decl_nodiscard void* mi_urealloc(void* p, size_t newsize, size_t* pusable_size_pre, size_t* pusable_size_post) mi_attr_noexcept {
  return mi_theap_realloc_zero_ex(_mi_theap_default(),p,SIZE_MAX,newsize, false, pusable_size_pre, pusable_size_post);
}

// Reallocate but free `p` on errors
static void* mi_theap_reallocf(mi_theap_t* xtheap, void* p, size_t newsize) mi_attr_noexcept {
  void* newp = mi_theap_realloc(xtheap, p, newsize);
  if (newp==NULL && p!=NULL) mi_free(p);
  return newp;
}

mi_decl_nodiscard void* mi_reallocf(void* p, size_t newsize) mi_attr_noexcept {
  return mi_theap_reallocf(_mi_theap_default(),p,newsize);
}

mi_decl_nodiscard void* mi_rezalloc_sized(void* p, size_t oldsize, size_t newsize) mi_attr_noexcept {
  return mi_theap_rezalloc_sized(_mi_theap_default(), p, oldsize, newsize);
}

mi_decl_nodiscard void* mi_recalloc_sized(void* p, size_t oldcount, size_t newcount, size_t size) mi_attr_noexcept {
  return mi_theap_recalloc_sized(_mi_theap_default(), p, oldcount, newcount, size);
}

mi_decl_nodiscard void* mi_heap_realloc(mi_heap_t* heap, void* p, size_t newsize) mi_attr_noexcept {
  return mi_theap_realloc(_mi_heap_theap(heap), p, newsize);
}

mi_decl_nodiscard void* mi_heap_reallocn(mi_heap_t* heap, void* p, size_t count, size_t size) mi_attr_noexcept {
  size_t total;
  if (mi_count_size_overflow(count, size, &total)) return NULL;
  return mi_theap_realloc(_mi_heap_theap(heap), p, total);
}

// Reallocate but free `p` on errors
mi_decl_nodiscard void* mi_heap_reallocf(mi_heap_t* heap, void* p, size_t newsize) mi_attr_noexcept {
  return mi_theap_reallocf(_mi_heap_theap(heap), p, newsize);
}

mi_decl_nodiscard void* mi_heap_rezalloc_sized(mi_heap_t* heap, void* p, size_t oldsize, size_t newsize) mi_attr_noexcept {
  return mi_theap_rezalloc_sized(_mi_heap_theap(heap), p, oldsize, newsize);
}

mi_decl_nodiscard void* mi_heap_recalloc_sized(mi_heap_t* heap, void* p, size_t oldcount, size_t newcount, size_t size) mi_attr_noexcept {
  return mi_theap_recalloc_sized(_mi_heap_theap(heap), p, oldcount, newcount, size);
}


// Deprecated binary compatible entry points that zero from the usable size of `p` (as `SIZE_MAX` is clamped to the usable size).

mi_decl_nodiscard void* (mi_rezalloc)(void* p, size_t newsize) mi_attr_noexcept {
  return mi_rezalloc_sized(p, SIZE_MAX, newsize);
}
mi_decl_nodiscard void* (mi_recalloc)(void* p, size_t newcount, size_t size) mi_attr_noexcept {
  return mi_recalloc_sized(p, SIZE_MAX, newcount, size);
}
mi_decl_nodiscard void* (mi_rezalloc_aligned)(void* p, size_t newsize, size_t alignment) mi_attr_noexcept {
  return mi_rezalloc_aligned_sized(p, SIZE_MAX, newsize, alignment);
}
mi_decl_nodiscard void* (mi_rezalloc_aligned_at)(void* p, size_t newsize, size_t alignment, size_t offset) mi_attr_noexcept {
  return mi_rezalloc_aligned_at_sized(p, SIZE_MAX, newsize, alignment, offset);
}
mi_decl_nodiscard void* (mi_recalloc_aligned)(void* p, size_t newcount, size_t size, size_t alignment) mi_attr_noexcept {
  return mi_recalloc_aligned_sized(p, SIZE_MAX, newcount, size, alignment);
}
mi_decl_nodiscard void* (mi_recalloc_aligned_at)(void* p, size_t newcount, size_t size, size_t alignment, size_t offset) mi_attr_noexcept {
  return mi_recalloc_aligned_at_sized(p, SIZE_MAX, newcount, size, alignment, offset);
}
mi_decl_nodiscard void* (mi_heap_rezalloc)(mi_heap_t* heap, void* p, size_t newsize) mi_attr_noexcept {
  return mi_heap_rezalloc_sized(heap, p, SIZE_MAX, newsize);
}
mi_decl_nodiscard void* (mi_heap_recalloc)(mi_heap_t* heap, void* p, size_t newcount, size_t size) mi_attr_noexcept {
  return mi_heap_recalloc_sized(heap, p, SIZE_MAX, newcount, size);
}
mi_decl_nodiscard void* (mi_heap_rezalloc_aligned)(mi_heap_t* heap, void* p, size_t newsize, size_t alignment) mi_attr_noexcept {
  return mi_heap_rezalloc_aligned_sized(heap, p, SIZE_MAX, newsize, alignment);
}
mi_decl_nodiscard void* (mi_heap_rezalloc_aligned_at)(mi_heap_t* heap, void* p, size_t newsize, size_t alignment, size_t offset) mi_attr_noexcept {
  return mi_heap_rezalloc_aligned_at_sized(heap, p, SIZE_MAX, newsize, alignment, offset);
}
mi_decl_nodiscard void* (mi_heap_recalloc_aligned)(mi_heap_t* heap, void* p, size_t newcount, size_t size, size_t alignment) mi_attr_noexcept {
  return mi_heap_recalloc_aligned_sized(heap, p, SIZE_MAX, newcount, size, alignment);
}
mi_decl_nodiscard void* (mi_heap_recalloc_aligned_at)(mi_heap_t* heap, void* p, size_t newcount, size_t size, size_t alignment, size_t offset) mi_attr_noexcept {
  return mi_heap_recalloc_aligned_at_sized(heap, p, SIZE_MAX, newcount, size, alignment, offset);
}
mi_decl_nodiscard void* (mi_theap_rezalloc)(mi_theap_t* theap, void* p, size_t newsize) mi_attr_noexcept {
  return mi_theap_rezalloc_sized(theap, p, SIZE_MAX, newsize);
}
mi_decl_nodiscard void* (mi_theap_rezalloc_aligned)(mi_theap_t* theap, void* p, size_t newsize, size_t alignment) mi_attr_noexcept {
  return mi_theap_rezalloc_aligned_sized(theap, p, SIZE_MAX, newsize, alignment);
}


// ------------------------------------------------------
// strdup, strndup, and realpath
// ------------------------------------------------------

// `strdup` using mi_malloc
mi_decl_nodiscard static mi_decl_restrict char* mi_theap_strdup(mi_theap_t* xtheap, const char* s) mi_attr_noexcept {
  if (s == NULL) return NULL;
  size_t len = _mi_strlen(s);
  if (len > MI_MAX_ALLOC_SIZE - 1) { errno = ENOMEM; return NULL; }  // prevent overflow on len+1
  char* t = (char*)mi_theap_malloc(xtheap,len+1);
  if (t == NULL) return NULL;
  mi_memcpy(t, s, len);
  t[len] = 0;
  return t;
}

mi_decl_nodiscard mi_decl_restrict char* mi_strdup(const char* s) mi_attr_noexcept {
  return mi_theap_strdup(_mi_theap_default(), s);
}

mi_decl_nodiscard mi_decl_restrict char* mi_heap_strdup(mi_heap_t* heap, const char* s) mi_attr_noexcept {
  return mi_theap_strdup(_mi_heap_theap(heap), s);
}

// `strndup` using mi_malloc
mi_decl_nodiscard static mi_decl_restrict char* mi_theap_strndup(mi_theap_t* xtheap, const char* s, size_t n) mi_attr_noexcept {
  if (s == NULL) return NULL;
  const size_t len = _mi_strnlen(s,n);  // len <= n
  if (len > MI_MAX_ALLOC_SIZE - 1) { errno = ENOMEM; return NULL; }  // prevent overflow on len+1
  char* t = (char*)mi_theap_malloc(xtheap, len+1);
  if (t == NULL) return NULL;
  mi_memcpy(t, s, len);
  t[len] = 0;
  return t;
}

mi_decl_nodiscard mi_decl_restrict char* mi_strndup(const char* s, size_t n) mi_attr_noexcept {
  return mi_theap_strndup(_mi_theap_default(),s,n);
}

mi_decl_nodiscard mi_decl_restrict char* mi_heap_strndup(mi_heap_t* heap, const char* s, size_t n) mi_attr_noexcept {
  return mi_theap_strndup(_mi_heap_theap(heap), s, n);
}

#ifndef __wasi__
// `realpath` using mi_malloc
#ifdef _WIN32
#ifndef PATH_MAX
#define PATH_MAX MAX_PATH
#endif

mi_decl_nodiscard static mi_decl_restrict char* mi_theap_realpath(mi_theap_t* xtheap, const char* fname, char* resolved_name) mi_attr_noexcept {
  // todo: use GetFullPathNameW to allow longer file names
  if (fname==NULL || *fname==0) {
    errno = EINVAL;
    return NULL;
  }
  char buf[PATH_MAX];
  DWORD res = GetFullPathNameA(fname, PATH_MAX, (resolved_name == NULL ? buf : resolved_name), NULL);
  if (res == 0) {
    DWORD err = GetLastError();
    switch (err) {
      case ERROR_LOCK_VIOLATION:
      case ERROR_SHARING_VIOLATION:
      case ERROR_INVALID_ACCESS:    errno = EACCES; break;
      case ERROR_INVALID_HANDLE:
      case ERROR_INVALID_FUNCTION:  errno = EINVAL; break;
      case ERROR_PATH_NOT_FOUND:    errno = ENOTDIR; break;
      case ERROR_FILE_NOT_FOUND:    errno = ENOENT; break;
      case ERROR_NOT_ENOUGH_MEMORY: errno = ENOMEM; break;
      default:                      errno = EIO;
    }
    return NULL;
  }
  else if (res > PATH_MAX) {
    errno = ENAMETOOLONG;
    return NULL;
  }
  else if (resolved_name != NULL) {
    return resolved_name;
  }
  else {
    return mi_theap_strndup(xtheap, buf, PATH_MAX);
  }
}

#else

#include <unistd.h>  // pathconf

static size_t mi_path_max(void) {
  static _Atomic(size_t) path_max; // = 0
  size_t pmax = mi_atomic_load_relaxed(&path_max);
  if (pmax == 0) {
    long m = 0;
    #ifdef _PC_PATH_MAX
    m = pathconf("/",_PC_PATH_MAX);
    #endif
    if (m <= 0) pmax = 4096;      // guess
    else if (m < 256) pmax = 256; // at least 256
    else if (m > 64*1024) pmax = 64*1024;  // at most 64 KiB
    else pmax = m;
    #ifdef PATH_MAX
    if (pmax < PATH_MAX) pmax = PATH_MAX;  // realpath requires at least PATH_MAX bytes
    #endif
    size_t expected = 0;
    mi_atomic_cas_strong_relaxed(&path_max, &expected, pmax);
  }
  return pmax;
}

char* mi_theap_realpath(mi_theap_t* xtheap, const char* fname, char* resolved_name) mi_attr_noexcept {
  if (resolved_name != NULL) {
    return realpath(fname,resolved_name);
  }
  else {
  /*
    char* rname = realpath(fname, NULL);
    if (rname == NULL) return NULL;
    char* result = mi_heap_strdup(heap, rname);
    mi_cfree(rname);  // note: may leak the original pointer if allocated internally with the system allocator
    // note: with ASAN realpath is intercepted and mi_cfree may leak the returned pointer :-(
    return result;
  */
    const size_t n  = mi_path_max();
    char* const buf = (char*)mi_theap_zalloc(xtheap,n+1);
    if (buf == NULL) {
      errno = ENOMEM;
      return NULL;
    }
    char* rname  = realpath(fname,buf);
    char* result = mi_theap_strndup(xtheap,rname,n); // ok if `rname==NULL`
    mi_free(buf);
    return result;
  }
}
#endif

mi_decl_nodiscard mi_decl_restrict char* mi_realpath(const char* fname, char* resolved_name) mi_attr_noexcept {
  return mi_theap_realpath(_mi_theap_default(),fname,resolved_name);
}

mi_decl_nodiscard mi_decl_restrict char* mi_heap_realpath(mi_heap_t* heap, const char* fname, char* resolved_name) mi_attr_noexcept {
  return mi_theap_realpath(_mi_heap_theap(heap), fname, resolved_name);
}
#endif

/*-------------------------------------------------------
C++ new and new_aligned
The standard requires calling into `get_new_handler` and
throwing the bad_alloc exception on failure. If we compile
with a C++ compiler we can implement this precisely. If we
use a C compiler we cannot throw a `bad_alloc` exception
but we call `abort` instead (i.e. not returning).
Also, the standard requires calling the new handler until
it returns false, but we limit the total calls; when the
limit is reached we fail as if there is no new handler.
-------------------------------------------------------*/
#define MI_TRY_NEW_MAX (4)

#ifdef __cplusplus
#include <new>
// throw `std::bad_alloc` (or return if exceptions are disabled)
static void mi_new_fail(void) {
  _mi_error_message(ENOMEM, "out of memory in 'new'");
  #if defined(_CPPUNWIND) || defined(__cpp_exceptions)  // exceptions are not always enabled
  throw std::bad_alloc();
  #endif
}
#else
// cannot throw in plain C, use abort
static void mi_new_fail(void) {
  _mi_error_message(ENOMEM, "out of memory in 'new'");
  abort();
}
#endif

// Call the C++ new handler if one is installed; returns `false` if there is none.
// Define MI_NO_CXX_NEW_HANDLER to never call the new handler (e.g. when only the C API is used);
// this also avoids defining or referencing `std::get_new_handler` (`_ZSt15get_new_handlerv`).
#if defined(MI_NO_CXX_NEW_HANDLER)
static bool mi_call_new_handler(size_t size) {
  MI_UNUSED(size);
  return false;
}
#elif defined(_MSC_VER)
// Use the CRT new handler, which `std::set_new_handler` also installs. This works in C as well
// and avoids importing `std::get_new_handler` from the C++ runtime DLL (issue #1511).
#include <malloc.h>  // _callnewh
static bool mi_call_new_handler(size_t size) {
  return (_callnewh(size) != 0);
}
#elif defined(__cplusplus)
static bool mi_call_new_handler(size_t size) {
  MI_UNUSED(size);
  #if (__cplusplus >= 201103L)
    std::new_handler h = std::get_new_handler();
  #else
    std::new_handler h = std::set_new_handler();
    std::set_new_handler(h);
  #endif
  if (h==NULL) return false;
  h();
  return true;
}
#else
// C build
typedef void (*std_new_handler_t)(void);

#if defined(__ELF__) && (defined(__GNUC__) || defined(__clang__))
// weak reference: only non-NULL if the C++ runtime is linked in
extern std_new_handler_t _ZSt15get_new_handlerv(void) __attribute__((weak));
static std_new_handler_t mi_get_new_handler(void) {
  return (_ZSt15get_new_handlerv != NULL ? _ZSt15get_new_handlerv() : NULL);
}
#elif defined(__GNUC__) || defined(__clang__)
// weak definition, as a weak reference to an absent symbol fails to link on macOS and Windows
std_new_handler_t __attribute__((weak)) _ZSt15get_new_handlerv(void) {
  return NULL;
}
static std_new_handler_t mi_get_new_handler(void) {
  return _ZSt15get_new_handlerv();
}
#else
static std_new_handler_t mi_get_new_handler(void) {
  return NULL;
}
#endif

static bool mi_call_new_handler(size_t size) {
  MI_UNUSED(size);
  std_new_handler_t h = mi_get_new_handler();
  if (h==NULL) return false;
  h();
  return true;
}
#endif

// Call the new handler, or fail (throw `std::bad_alloc` or abort) if there is none.
static bool mi_try_new_handler(size_t size) {
  if (!mi_call_new_handler(size)) {
    mi_new_fail();
    return false;
  }
  return true;
}

// Called when a `new` allocation cannot be retried after invoking the new handler.
// Throws `std::bad_alloc` (or aborts in C) so a throwing `new` never returns NULL;
// only returns NULL in C++ when exceptions are disabled.
static mi_decl_noinline void* mi_new_fail_null(void) {
  mi_new_fail();
  return NULL;
}

// on overflow we invoke the new handler once and then fail
static mi_decl_noinline mi_decl_restrict void* mi_try_new_handler_null(void) {
  if (!mi_try_new_handler(SIZE_MAX)) return NULL;
  return mi_new_fail_null();
}

// called when an allocation fails and the new handler needs to be invoked
static mi_decl_noinline void* mi_theap_new_handler(mi_theap_t* theap, size_t size) {
  for(int i = 0; i < MI_TRY_NEW_MAX; i++) {
    if (!mi_try_new_handler(size)) return NULL;
    if (size > MI_MAX_ALLOC_SIZE) break; // call try_new_handler at least once
    void* const p = mi_theap_malloc(theap,size);
    if (p != NULL) return p;
  }
  return mi_new_fail_null();
}

#if MI_SAMPLE==2
static mi_decl_noinline void* mi_theap_malloc_sampled_new(mi_theap_t* theap, size_t req_size, bool zero, mi_page_t** ppage) {
  void* p = _mi_theap_malloc_sampled(theap, req_size, zero, ppage);
  if mi_unlikely(p == NULL) {
    return mi_theap_new_handler(theap, req_size);
  }
  return p;
}
#endif

// Fast tail calling allocation that invokes the new handler on failure (through `mi_malloc_generic_new`)
// (always inlined into `mi_new` as with an encoded free list the fast path can otherwise become too large to inline)
static mi_decl_forceinline mi_decl_restrict void* mi_theap_alloc_new_inline(mi_theap_t* theap, size_t size) {
  // fast path for small objects
  #if MI_THEAP_INITASNULL
  if mi_likely(theap!=NULL && size <= MI_SMALL_SIZE_MAX)
  #else
  if mi_likely(size <= MI_SMALL_SIZE_MAX)
  #endif
  {
    return mi_theap_nonnull_xmalloc_small_zero(theap, size, false /* is wsize? */, false /* zero */, true /* is_new */, NULL);
  }
  else {
    return mi_malloc_generic_new(theap, size + MI_PADDING_SIZE, 0, NULL);
  }
}

mi_decl_nodiscard mi_decl_restrict void* mi_theap_alloc_new(mi_theap_t* theap, size_t size) {
  return mi_theap_alloc_new_inline(theap, size);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_new(size_t size) {
  return mi_theap_alloc_new_inline(_mi_theap_default(), size);
}

mi_decl_nodiscard static mi_decl_noinline mi_decl_restrict void* mi_heap_init_new(mi_heap_t* heap, size_t size) {
  return mi_theap_alloc_new(_mi_heap_theap_get_or_init(heap), size);
}
mi_decl_nodiscard mi_decl_restrict void* mi_heap_alloc_new(mi_heap_t* heap, size_t size) {
  mi_theap_t* const theap = _mi_heap_theap_cached(heap);
  if mi_likely(theap!=NULL) { return mi_theap_alloc_new_inline(theap, size); }
                       else { return mi_heap_init_new(heap, size); }
}

mi_decl_nodiscard mi_decl_restrict void* mi_theap_alloc_new_n(mi_theap_t* theap, size_t count, size_t size) {
  size_t total;
  if mi_unlikely(mi_count_size_overflow(count, size, &total)) {
    return mi_try_new_handler_null();  // on overflow we tail invoke the try_new_handler once to potentially throw std::bad_alloc
  }
  else {
    return mi_theap_alloc_new(theap,total);
  }
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_new_n(size_t count, size_t size) {
  return mi_theap_alloc_new_n(_mi_theap_default(), count, size);
}

mi_decl_nodiscard static mi_decl_noinline mi_decl_restrict void* mi_heap_init_new_n(mi_heap_t* heap, size_t count, size_t size) {
  return mi_theap_alloc_new_n(_mi_heap_theap_get_or_init(heap), count, size);
}
mi_decl_nodiscard mi_decl_restrict void* mi_heap_alloc_new_n(mi_heap_t* heap, size_t count, size_t size) {
  mi_theap_t* const theap = _mi_heap_theap_cached(heap);
  if mi_likely(theap!=NULL) { return mi_theap_alloc_new_n(theap, count, size); }
                       else { return mi_heap_init_new_n(heap, count, size); }
}

mi_decl_nodiscard mi_decl_restrict void* mi_theap_alloc_new_nothrow(mi_theap_t* theap, size_t size) mi_attr_noexcept {
  return mi_theap_malloc(theap,size);
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_new_nothrow(size_t size) mi_attr_noexcept {
  return mi_malloc(size);
}

static mi_decl_noinline void* mi_try_new_aligned(size_t size, size_t alignment) {
  for(int i = 0; i < MI_TRY_NEW_MAX; i++) {
    if (!mi_try_new_handler(size)) return NULL;
    if (!mi_alignment_is_valid(alignment) || size > MI_MAX_ALLOC_SIZE) break;
    void* const p = mi_malloc_aligned(size,alignment);
    if (p != NULL) return p;
  }
  return mi_new_fail_null();
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_new_aligned(size_t size, size_t alignment) {
  void* p = mi_malloc_aligned(size, alignment);
  if mi_unlikely(p==NULL) return mi_try_new_aligned(size,alignment);
  return p;
}

mi_decl_nodiscard mi_decl_func_align mi_decl_restrict void* mi_new_aligned_nothrow(size_t size, size_t alignment) mi_attr_noexcept {
  return mi_malloc_aligned(size, alignment);
}

static mi_decl_noinline void* mi_try_new_realloc(void* p, size_t newsize) {
  for(int i = 0; i < MI_TRY_NEW_MAX; i++) {
    if (!mi_try_new_handler(newsize)) return NULL;
    if (newsize > MI_MAX_ALLOC_SIZE) break;
    void* const q = mi_realloc(p,newsize);
    if (q != NULL) return q;
  }
  return mi_new_fail_null();
}

mi_decl_nodiscard void* mi_new_realloc(void* p, size_t newsize) {
  void* q = mi_realloc(p, newsize);
  if (q == NULL) return mi_try_new_realloc(p,newsize);
  return q;
}

mi_decl_nodiscard void* mi_new_reallocn(void* p, size_t newcount, size_t size) {
  size_t total;
  if mi_unlikely(mi_count_size_overflow(newcount, size, &total)) {
    return mi_try_new_handler_null();
  }
  else {
    return mi_new_realloc(p, total);
  }
}

// ------------------------------------------------------
// ensure explicit external inline definitions are emitted!
// ------------------------------------------------------

#if defined(__cplusplus) || defined(_MSC_VER)
void* _mi_externs[] = {
  (void*)&_mi_page_malloc_zero,
  (void*)&_mi_theap_malloc_zero,
  (void*)&mi_theap_malloc,
  (void*)&mi_theap_zalloc,
  (void*)&mi_theap_malloc_small,
  (void*)&mi_theap_zalloc_small,
  (void*)&mi_theap_calloc,
  (void*)&mi_malloc,
  (void*)&mi_malloc_small,
  (void*)&mi_zalloc,
  (void*)&mi_zalloc_small,
  (void*)&mi_heap_malloc,
  (void*)&mi_heap_malloc_small
  // (void*)&mi_theap_alloc_new,
  // (void*)&mi_theap_alloc_new_n
};
#endif
