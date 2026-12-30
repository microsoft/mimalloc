/* ----------------------------------------------------------------------------
Copyright (c) 2018-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Walloc-size-larger-than="
#endif

/*
Testing allocators is difficult as bugs may only surface after particular
allocation patterns. The main approach to testing _mimalloc_ is therefore
to have extensive internal invariant checking (see `page_is_valid` in `alloc/page.c`
for example), which is enabled in debug mode with `-DMI_DEBUG_FULL=ON`.
The main testing is then to run `mimalloc-bench` [1] using full invariant checking
to catch any potential problems over a wide range of intensive allocation bench
marks.

However, this does not test well for the entire API surface. In this test file
we therefore test the API over various inputs. Please add more tests :-)

[1] https://github.com/daanx/mimalloc-bench
*/

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <string.h>

#ifdef __cplusplus
#include <new>
#include <vector>
#endif

#include "mimalloc.h"
#include "mimalloc-stats.h"
// #include "mimalloc/internal.h"
#include "mimalloc/types.h" // for MI_DEBUG and MI_PAGE_MAX_OVERALLOC_ALIGN
#include "mimalloc/prim/prim-mte.h"  // mi_ptr_with_memtag, mi_ptr_memtag, mi_ptr_memtag_meta

#include "testhelper.h"


// ---------------------------------------------------------------------------
// Test functions
// ---------------------------------------------------------------------------
bool test_theap1(void);
bool test_theap2(void);
bool test_theap_arena_destroy(void);
bool test_theap_arena_delete(void);
bool test_stl_allocator1(void);
bool test_stl_allocator2(void);
bool test_stl_allocator_aligned(void);

bool test_stl_theap_allocator1(void);
bool test_stl_theap_allocator2(void);
bool test_stl_theap_allocator3(void);
bool test_stl_theap_allocator4(void);

static bool test_zero_aligned_first(void);
static bool test_aligned_all(void);
static bool test_heap_destroy_xthread_free(void);
static bool test_heap_destroy_stale_theap(void);
static bool test_thread_done_no_reinit(void);
static bool test_collect_fresh_thread(void);
static bool test_subproc_destroy_subarenas(void);
static uint8_t* fresh_realloc_block;
static bool realloc_first_on_thread(void) {
  uint8_t* q = (uint8_t*)mi_realloc(fresh_realloc_block, 256);
  if (q == NULL) return false;
  fresh_realloc_block = q;
  return (q[0] == 42);
}
static mi_heap_t* realloc_reserve_heap;
static bool realloc_reserve_on_thread(void) {  // a non-huge cross-thread realloc of a reserved block does not reserve OS memory
  mi_free(mi_heap_malloc(realloc_reserve_heap, 8));  // initialize the theap
  mi_stats_t_decl(stats0);
  mi_stats_get(&stats0);
  uint8_t* q = (uint8_t*)mi_heap_realloc(realloc_reserve_heap, fresh_realloc_block, MI_LARGE_MAX_OBJ_SIZE);
  mi_stats_t_decl(stats1);
  mi_stats_get(&stats1);
  if (q == NULL) return false;
  fresh_realloc_block = q;
  return (q[0] == 42 && stats1.mmap_calls.total == stats0.mmap_calls.total);
}
static bool test_thread_heap_release(void);
static bool test_heap_delete_concurrent_free(void);
#ifdef __cplusplus
static bool test_new_first(void);
#endif

#if !MI_QSBR
static void mi_cdecl qsbr_record_error(int err, void* arg) {
  *(int*)arg = err;
}
#endif

static bool mem_has_vals(const uint8_t* p, size_t size, uint8_t val) {
  if (p==NULL) return false;
  if (size==0) return true;
  return (p[0] == val && memcmp(p, p + 1, size - 1) == 0);  // all bytes equal the first one (fast even in debug builds)
}
static bool mem_is_zero(const void* p, size_t size) {
  return mem_has_vals((const uint8_t*)p,size,0);
}

// Fill (or check) `p[from,to)` with a different non-zero value per 4 KiB chunk (to detect misplaced OS pages).
static bool mem_chunks(uint8_t* p, size_t from, size_t to, uint8_t seed, bool fill) {
  for (size_t ofs = from, end; ofs < to; ofs = end) {
    end = (ofs/4096 + 1)*4096;
    if (end > to) { end = to; }
    const uint8_t val = (uint8_t)(1 + (seed + ofs/4096) % 251);
    if (fill) { memset(p + ofs, val, end - ofs); }
    else if (!mem_has_vals(p + ofs, end - ofs, val)) return false;
  }
  return true;
}

// size sweeps use a larger odd multiple of the step beyond the smallest sizes (so all residues
// modulo the power-of-two alignments are still covered); with `MI_TEST_LIGHT` the steps are larger
// and repeated tests run fewer iterations (and even fewer with `MI_TEST_LIGHT=2`)
#if MI_TEST_LIGHT >= 2
#define MI_TEST_SIZE_STEP(size,step)  ((size) < 64 ? (step) : 15*(step))
#define MI_TEST_LARGE_STEP            (6*1024)
#define MI_TEST_ITERS(n)              ((n)/8)
#elif MI_TEST_LIGHT
#define MI_TEST_SIZE_STEP(size,step)  ((size) < 128 ? (step) : 7*(step))
#define MI_TEST_LARGE_STEP            (3*1024)
#define MI_TEST_ITERS(n)              ((n)/4)
#else
#define MI_TEST_SIZE_STEP(size,step)  ((size) < 256 ? (step) : 3*(step))
#define MI_TEST_LARGE_STEP            (1024)
#define MI_TEST_ITERS(n)              (n)
#endif
// small size sweeps stay dense around the `MI_SMALL_SIZE_MAX` boundary
#define MI_TEST_SMALL_SIZE_STEP(size) ((size) + 8 >= MI_SMALL_SIZE_MAX && (size) <= MI_SMALL_SIZE_MAX + 8 ? 1 : MI_TEST_SIZE_STEP(size,1))

// ---------------------------------------------------------------------------
// Main testing
// ---------------------------------------------------------------------------
int main(void) {
  mi_options_print();
  mi_option_disable(mi_option_verbose);

  CHECK_BODY("pointer-address-and-memtag") {
    uint8_t area[128];
    for (size_t tag = 0; tag < 16; tag++) {
      void* p = mi_ptr_with_memtag(area, tag);
      void* q = mi_ptr_with_addr(p, mi_addr(area) + 32);
      result = result && mi_addr(p) == mi_addr(area) && mi_addr(q) == mi_addr(area + 32);
      #if MI_MTE
      result = result && mi_ptr_memtag(p) == tag;
      #else
      result = result && mi_ptr_memtag(p) == 0;
      #endif
      result = result && mi_ptr_memtag(q) == mi_ptr_memtag(p);
      result = result && mi_ptr_memtag_meta(q) == area + 32;
    }
    #if MI_MTE
    // Ignored pointer bits are not logical memory-tag bits.
    void* p = (void*)((uintptr_t)mi_ptr_with_memtag(area, 5) | (~MI_PTR_ADDR_MASK & ~MI_PTR_MEMTAG_MASK));
    result = result && mi_addr(p) == mi_addr(area) && mi_ptr_memtag(p) == 5;
    result = result && mi_ptr_with_memtag(p, 0xF5) == mi_ptr_with_memtag(area, 5);
    #endif
  };
  CHECK_BODY("pointer-pack-rederive") {
    uint8_t area[128];
    for (size_t tag = 0; tag < 16; tag++) {
      void* p = mi_ptr_with_memtag(mi_ptr_bounded(area + 32, 16), tag);
      void* auth = mi_ptr_with_memtag(area, tag ^ 1);
      void* unpacked = mi_ptr_unpack(auth, mi_ptr_pack(p));
      void* derived = mi_ptr_rederive(auth, p);
      result = result && mi_addr(unpacked) == mi_addr(p) && mi_addr(derived) == mi_addr(p);
      result = result && mi_ptr_memtag(unpacked) == mi_ptr_memtag(p) && mi_ptr_memtag(derived) == mi_ptr_memtag(p);
      // Recover authority before moving outside the user's bounds.
      void* base = mi_ptr_with_addr(derived, mi_addr(area));
      result = result && mi_addr(base) == mi_addr(area) && mi_ptr_memtag(base) == mi_ptr_memtag(p);
      #if MI_CHERI
      result = result && __builtin_cheri_tag_get(unpacked) && __builtin_cheri_tag_get(base);
      result = result && __builtin_cheri_base_get(unpacked) == __builtin_cheri_base_get(auth);
      result = result && __builtin_cheri_length_get(unpacked) == __builtin_cheri_length_get(auth);
      result = result && __builtin_cheri_base_get(base) == __builtin_cheri_base_get(auth);
      result = result && __builtin_cheri_length_get(base) == __builtin_cheri_length_get(auth);
      #endif
    }
  };

  // ---------------------------------------------------
  // Malloc
  // ---------------------------------------------------

  CHECK_BODY("malloc-zero") {
    void* p = mi_malloc(0);
    result = (p != NULL);
    mi_free(p);
  };
  CHECK_BODY("malloc-nomem1") {
    result = (mi_malloc((size_t)PTRDIFF_MAX + (size_t)1) == NULL);
  };
  CHECK_BODY("malloc-free-null") {
    mi_free(NULL);
  };
  #if MI_INTPTR_BITS > 32
  CHECK_BODY("malloc-free-invalid-low") {
    mi_cfree((void*)(MI_ZU(0x0000000003990080))); // issue #1087
  };
  #endif
  CHECK_BODY("calloc-overflow") {
    // use (size_t)&mi_calloc to get some number without triggering compiler warnings
    result = (mi_calloc((size_t)&mi_calloc | 1024,SIZE_MAX/1000) == NULL);  // `| 1024` as on wasm function pointers are small indices
  };
  CHECK_BODY("malloc-large") {   // see PR #544.
    void* p = mi_malloc(67108872);
    mi_free(p);
  };
  CHECK_BODY("malloc-size") {
    void* p = mi_malloc(42);
    result = (mi_malloc_size(p) >= 42 && mi_malloc_usable_size(p) >= 42);
    mi_free(p);
  };

  CHECK_BODY("calloc0") {
    void* p = mi_calloc(0,1000);
    const size_t usable = mi_usable_size(p);
    result = (usable <= 16);
    mi_free(p);
  };

  CHECK_BODY("mi_urealloc_invalid") {
    void* p = mi_malloc(64);
    size_t pre, post;
    void* q = mi_urealloc((char*)p + 3, 58, &pre, &post);  // stays in place in release (no interior pointer check)
    const bool moved = (q!=NULL && q!=(uint8_t*)p+3);      // can move if `p` is guarded (as guarded pages allow interior pointers)
    mi_free(moved ? q : p);                                // if moved, `p` was freed by the realloc
    #if MI_GUARDED
    result = true;
    #else
    result = !moved;
    #endif
  }

  // ---------------------------------------------------
  // Extended
  // ---------------------------------------------------
  CHECK_BODY("posix_memalign1") {
    void* p = &p;
    int err = mi_posix_memalign(&p, sizeof(void*), 32);
    result = ((err==0 && (uintptr_t)p % sizeof(void*) == 0) || p==&p);
    mi_free(p);
  };
  CHECK_BODY("posix_memalign_no_align") {
    void* p = &p;
    int err = mi_posix_memalign(&p, 3, 32);
    result = (err==EINVAL && p==&p);
  };
  CHECK_BODY("posix_memalign_zero") {
    void* p = &p;
    int err = mi_posix_memalign(&p, sizeof(void*), 0);
    mi_free(p);
    result = (err==0);
  };
  CHECK_BODY("posix_memalign_nopow2") {
    void* p = &p;
    int err = mi_posix_memalign(&p, 3*sizeof(void*), 32);
    result = (err==EINVAL && p==&p);
  };
  CHECK_BODY("posix_memalign_nomem") {
    void* p = &p;
    int err = mi_posix_memalign(&p, sizeof(void*), SIZE_MAX);
    result = (err==ENOMEM && p==&p);
  };

  // ---------------------------------------------------
  // Aligned API
  // ---------------------------------------------------
  CHECK_BODY("malloc-aligned1") {
    void* p = mi_malloc_aligned(32,32); result = (p != NULL && (uintptr_t)(p) % 32 == 0); mi_free(p);
  };
  CHECK_BODY("malloc-aligned2") {
    void* p = mi_malloc_aligned(48,32); result = (p != NULL && (uintptr_t)(p) % 32 == 0); mi_free(p);
  };
  CHECK_BODY("malloc-aligned3") {
    void* p1 = mi_malloc_aligned(48,32); bool result1 = (p1 != NULL && (uintptr_t)(p1) % 32 == 0);
    void* p2 = mi_malloc_aligned(48,32); bool result2 = (p2 != NULL && (uintptr_t)(p2) % 32 == 0);
    mi_free(p2);
    mi_free(p1);
    result = (result1&&result2);
  };
  CHECK_BODY("malloc-aligned4") {
    void* p;
    bool ok = true;
    for (int i = 0; i < 8 && ok; i++) {
      p = mi_malloc_aligned(8, 16);
      ok = (p != NULL && (uintptr_t)(p) % 16 == 0); mi_free(p);
    }
    result = ok;
  };
  CHECK_BODY("free-size-aligned-overaligned") { // issue #1400
    const size_t size = 8;
    const size_t alignment = 16 * 1024;
    void* p[200];
    bool ok = true;
    for (size_t i = 0; i < 200; i++) {
      p[i] = mi_malloc_aligned(size, alignment);
      ok = ok && (p[i] != NULL) && ((uintptr_t)p[i] % alignment == 0);
    }
    for (size_t i = 0; i < 200; i++) {
      mi_free_sized_aligned(p[i], size, alignment);
    }
    result = ok;
  };
  CHECK_BODY("malloc-aligned5") {
    void* p = mi_malloc_aligned(4097,4096);
    size_t usable = mi_usable_size(p);
    result = (usable >= 4097 && usable < 16000);
    fprintf(stderr, "malloc_aligned5: usable size: %zi.  ", usable);
    mi_free(p);
  };
  /*
  CHECK_BODY("malloc-aligned6") {
    bool ok = true;
    for (size_t align = 1; align <= MI_PAGE_MAX_OVERALLOC_ALIGN && ok; align *= 2) {
      void* ps[8];
      for (int i = 0; i < 8 && ok; i++) {
        ps[i] = mi_malloc_aligned(align*13  // size
                                 , align);
        if (ps[i] == NULL || (uintptr_t)(ps[i]) % align != 0) {
          ok = false;
        }
      }
      for (int i = 0; i < 8 && ok; i++) {
        mi_free(ps[i]);
      }
    }
    result = ok;
  };
  */
  CHECK_BODY("malloc-aligned7") {
    void* p = mi_malloc_aligned(1024,MI_PAGE_MAX_OVERALLOC_ALIGN);
    mi_free(p);
    result = ((uintptr_t)p % MI_PAGE_MAX_OVERALLOC_ALIGN) == 0;
  };
  CHECK_BODY("malloc-aligned8") {
    bool ok = true;
    for (int i = 0; i < 5 && ok; i++) {
      int n = (1 << i);
      void* p = mi_malloc_aligned(1024, n * MI_PAGE_MAX_OVERALLOC_ALIGN);
      ok = ((uintptr_t)p % (n*MI_PAGE_MAX_OVERALLOC_ALIGN)) == 0;
      mi_free(p);
    }
    result = ok;
  };

  CHECK_BODY("malloc-aligned9") { // test large alignments
    bool ok = true;
    void* p[8];
    const int max_align_shift =
      #if SIZE_MAX > UINT32_MAX
      28  /* up to 64 MiB alignment */
      #else
      20
      #endif
      ;
    size_t sizes[8] = { 8, 512, 1024 * 1024, MI_PAGE_MAX_OVERALLOC_ALIGN, MI_PAGE_MAX_OVERALLOC_ALIGN + 1, 2 * MI_PAGE_MAX_OVERALLOC_ALIGN, 8 * MI_PAGE_MAX_OVERALLOC_ALIGN, 0 };
    for (int i = 0; i < max_align_shift && ok; i++) {
      int align = (1 << i);
      for (int j = 0; j < 8 && ok; j++) {
        p[j] = mi_zalloc_aligned(sizes[j], align);
        ok = ((uintptr_t)p[j] % align) == 0;
      }
      for (int j = 0; j < 8; j++) {
        mi_free(p[j]);
      }
    }
    result = ok;
  };

  CHECK_BODY("malloc-aligned9a") { // test large alignments
    void* p = mi_zalloc_aligned(1024 * 1024, 2);
    mi_free(p);
    p = mi_zalloc_aligned(1024 * 1024, 2);
    mi_free(p);
    result = true;
  };

  CHECK_BODY("new-aligned") {  // `new` must be `MI_NEW_ALIGN` aligned for sizes of at least `MI_NEW_ALIGN` (even if `MI_MAX_ALIGN_SIZE` is smaller)
    bool ok = true;
    for (size_t size = MI_NEW_ALIGN; size < 20000*MI_NEW_ALIGN && ok; size += 1 + size/8) {
      void* p[5];
      p[0] = mi_new(size);
      p[1] = mi_new_n(1, size);
      p[2] = mi_new_nothrow(size);
      p[3] = mi_heap_alloc_new(mi_heap_main(), size);
      p[4] = mi_new_realloc(mi_new(size/2 + 8), size);
      for (int i = 0; i < 5; i++) {
        ok = ok && (p[i] != NULL) && (((uintptr_t)p[i] % MI_NEW_ALIGN) == 0);
        mi_free(p[i]);
      }
    }
    result = ok;
  };

  CHECK_BODY("heap-new-aligned") {
    mi_heap_t* heap = mi_heap_new();
    bool ok = true;
    for (size_t align = 8; align <= 4096 && ok; align *= 2) {
      for (size_t size = 1; size < 3*align && ok; size += 1 + size/4) {
        void* p = mi_heap_alloc_new_aligned(heap, size, align);
        ok = (p != NULL && ((uintptr_t)p % align) == 0 && mi_heap_contains(heap, p));
        mi_free(p);
      }
    }
    mi_heap_delete(heap);
    result = ok;
  };

  CHECK_BODY("malloc-aligned10") {
    bool ok = true;
    void* p[10+1];
    int align;
    int j;
    for(j = 0, align = 1; j <= 10 && ok; align *= 2, j++ ) {
      p[j] = mi_malloc_aligned(43 + align, align);
      ok = ((uintptr_t)p[j] % align) == 0;
    }
    for ( ; j > 0; j--) {
      mi_free(p[j-1]);
    }
    result = ok;
  }
  //CHECK_BODY("malloc_aligned11") {
  //  mi_theap_t* theap = mi_theap_new();
  //  void* p = mi_theap_malloc_aligned(theap, 33554426, 8);
  //  result = mi_theap_contains_block(theap, p);
  //  mi_theap_destroy(theap);
  //}
  CHECK_BODY("mimalloc-aligned12") {
    void* p = mi_malloc_aligned(0x100, 0x100);
    result = (((uintptr_t)p % 0x100) == 0); // #602
    mi_free(p);
  }

  CHECK_BODY("mimalloc-aligned13") {
    bool ok = true;
    for( size_t size = 1; size <= (MI_SMALL_SIZE_MAX * 2) && ok; size += MI_TEST_SMALL_SIZE_STEP(size) ) {
      for(size_t align = 1; align <= size && ok; align *= 2 ) {
        void* p[10];
        for(int i = 0; i < 10 && ok; i++) {
          p[i] = mi_malloc_aligned(size,align);;
          ok = (p[i] != NULL && ((uintptr_t)(p[i]) % align) == 0);
        }
        for(int i = 0; i < 10 && ok; i++) {
          mi_free(p[i]);
        }
      }
    }
    result = ok;
  }
  CHECK_BODY("mimalloc-size-aligned14") {
    bool ok = true;
    for( size_t size = 1; size <= (MI_SMALL_SIZE_MAX * 2) && ok; size += MI_TEST_SMALL_SIZE_STEP(size) ) {
      for(size_t align = 1; align <= 16*size && ok; align *= 2) {
        void* p[10];
        for(int i = 0; i < 10 && ok; i++) {
          p[i] = mi_malloc_aligned(size,align);;
          ok = (p[i] != NULL && ((uintptr_t)(p[i]) % align) == 0);
        }
        for(int i = 0; i < 10 && ok; i++) {
          mi_free_sized_aligned(p[i],size,align);
        }
      }
    }
    result = ok;
  }
  CHECK_BODY("mimalloc-aligned15") {
    result = test_aligned_all();
  }
  CHECK_BODY("malloc-aligned-at1") {
    void* p = mi_malloc_aligned_at(48,32,0); result = (p != NULL && ((uintptr_t)(p) + 0) % 32 == 0); mi_free(p);
  };
  CHECK_BODY("malloc-aligned-at2") {
    void* p = mi_malloc_aligned_at(50,32,8); result = (p != NULL && ((uintptr_t)(p) + 8) % 32 == 0); mi_free(p);
  };
  CHECK_BODY("malloc-aligned-at3") {  // large alignment at an offset (below the slice size minus 4 KiB)
    const size_t slice = MI_PAGE_MAX_OVERALLOC_ALIGN;
    const size_t align = 4*slice;
    const size_t offsets[] = { 8, 4096 + 16, slice - 8*1024, 3*align + 64 };
    result = true;
    for (size_t i = 0; i < sizeof(offsets)/sizeof(offsets[0]) && result; i++) {
      const size_t ofs = offsets[i];
      uint8_t* p = (uint8_t*)mi_zalloc_aligned_at(100, align, ofs);
      result = (p != NULL && ((uintptr_t)p + ofs) % align == 0 && mi_usable_size(p) >= 100 && p[0] == 0 && p[99] == 0);
      if (result) { p[0] = 42; }
      uint8_t* q = (uint8_t*)mi_realloc_aligned_at(p, 300*1024, align, ofs);
      result = result && q != NULL && ((uintptr_t)q + ofs) % align == 0 && q[0] == 42;
      mi_free(q != NULL ? q : p);
    }
    errno = 0;
    void* p = mi_malloc_aligned_at(100, align, slice - 4096 + 1);  // too large offset
    result = result && p == NULL && errno == EINVAL;
    mi_free(p);
  };
  CHECK_BODY("realloc-aligned-from-offset") {  // realloc to a small alignment must realign a pointer allocated at an offset
    void* p = mi_malloc_aligned_at(16,16,4);
    void* q = mi_realloc_aligned(p,16,sizeof(void*));
    result = (p != NULL && q != NULL && (uintptr_t)q % sizeof(void*) == 0); mi_free(q);
  };
  CHECK_BODY("memalign1") {
    void* p;
    bool ok = true;
    for (int i = 0; i < 8 && ok; i++) {
      p = mi_memalign(16,8);
      ok = (p != NULL && (uintptr_t)(p) % 16 == 0); mi_free(p);
    }
    result = ok;
  };
  CHECK_BODY("zalloc-csize-large") {
    // mi_theap_zalloc_csize must zero its large branch too: it used to
    // delegate sizes above MI_SMALL_SIZE_MAX to the plain malloc path.
    mi_theap_t* theap = mi_theap_get_default();
    size_t size = MI_SMALL_SIZE_MAX + 64;
    bool ok = true;
    for (int round = 0; round < 16 && ok; round++) {
      uint8_t* junk = (uint8_t*)mi_theap_malloc(theap, size);
      memset(junk, 0xAB, size);
      mi_free(junk);
      uint8_t* z = (uint8_t*)mi_theap_zalloc_csize(theap, size);
      ok = mem_is_zero(z, size);
      mi_free(z);
    }
    result = ok;
  };
  CHECK_BODY("csize-small") {
    // the small branch of the csize helpers (and `mi_malloc_tp`) calls the wsize allocation
    // functions, which must be exported to link against the shared library (issue #1512)
    mi_theap_t* theap = mi_theap_get_default();
    uint8_t* p1 = (uint8_t*)mi_malloc_csize(24);
    uint8_t* p2 = (uint8_t*)mi_zalloc_csize(24);
    uint8_t* p3 = (uint8_t*)mi_theap_malloc_csize(theap, 24);
    uint8_t* p4 = (uint8_t*)mi_theap_zalloc_csize(theap, 24);
    result = (p1 != NULL && p3 != NULL && mem_is_zero(p2, 24) && mem_is_zero(p4, 24));
    mi_free_csize(p1, 24); mi_free_csize(p2, 24);
    mi_free_csize(p3, 24); mi_free_csize(p4, 24);
  };
  CHECK_BODY("zalloc-aligned-small1") {
    size_t zalloc_size = MI_SMALL_SIZE_MAX / 2;
    uint8_t* p = (uint8_t*)mi_zalloc_aligned(zalloc_size, MI_MAX_ALIGN_SIZE * 2);
    result = mem_is_zero(p, zalloc_size);
    mi_free(p);
  };
  CHECK_BODY("rezalloc_aligned-small1") {
    size_t zalloc_size = MI_SMALL_SIZE_MAX / 2;
    uint8_t* p = (uint8_t*)mi_zalloc_aligned(zalloc_size, MI_MAX_ALIGN_SIZE * 2);
    result = mem_is_zero(p, zalloc_size);
    p = (uint8_t*)mi_rezalloc_aligned(p, zalloc_size, 3*zalloc_size, MI_MAX_ALIGN_SIZE * 2);
    zalloc_size *= 3;
    result = result && mem_is_zero(p, zalloc_size);
    mi_free(p);
  };

  CHECK_BODY("rezalloc_aligned_zeros") {  // issue #763
    size_t alignment = 1024;
    size_t n = 1024 * 6;
    void* ptr = mi_zalloc_aligned(n, alignment);
    assert(mem_is_zero(ptr,n));
    memset(ptr,123,n/2);

    ptr = mi_rezalloc_aligned(ptr, n, n/2, alignment);
    assert(mem_has_vals((uint8_t*)ptr,n/2,123));

    ptr = mi_rezalloc_aligned(ptr, n/2, n, alignment);
    assert(mem_has_vals((uint8_t*)ptr,n/2,123));
    result = mem_is_zero((uint8_t*)ptr + n/2, n/2);
    mi_free(ptr);
  }

  #if !MI_QSBR
  CHECK_BODY("heap-qsbr-unavailable") {
    int err = 0;
    mi_register_error(&qsbr_record_error, &err);
    mi_heap_t* heap = mi_heap_new_qsbr();
    mi_register_error(NULL, NULL);
    result = (heap == NULL && err == ENOSYS);
    if (heap != NULL) { mi_heap_destroy(heap); }
  }
  #endif

  CHECK_BODY("heap_aligned1") {
    mi_heap_t* heap = mi_heap_new();
    const size_t alignment = 128 * 1024;  // 128 KiB
    const size_t buffer_size = 1 * 1024 * 1024;  // 1 MiB
    void* buffer = mi_heap_malloc_aligned(heap, buffer_size, alignment);
    bool nonnull = (buffer != NULL);
    assert(nonnull);
    const bool is_aligned = ((uintptr_t)buffer % alignment) == 0;
    assert(is_aligned);
    mi_free(buffer);
    mi_heap_destroy(heap);
    result = (nonnull && is_aligned);
  }

  // ---------------------------------------------------
  // Reallocation
  // ---------------------------------------------------
  CHECK_BODY("realloc-null") {
    void* p = mi_realloc(NULL,4);
    result = (p != NULL);
    mi_free(p);
  };

  CHECK_BODY("realloc-null-sizezero") {
    void* p = mi_realloc(NULL,0);  // <https://en.cppreference.com/w/c/memory/realloc> "If ptr is NULL, the behavior is the same as calling malloc(new_size)."
    result = (p != NULL);
    mi_free(p);
  };

  CHECK_BODY("realloc-sizezero") {
    void* p = mi_malloc(4);
    void* q = mi_realloc(p, 0);
    result = (q != NULL);
    mi_free(q);
  };

  CHECK_BODY("realloc-shrink") {  // issue #1488
    void* p = mi_malloc(4096);
    const size_t size = mi_usable_size(p);
    void* q = mi_realloc(p, size - size/16);          // little waste: stays in place
    result = (q == p);
    void* r = mi_realloc(q, size/2 + 16);              // too much waste: shrinks
    result = result && (r != NULL && mi_usable_size(r) < size - size/8);
    void* s = mi_realloc_aligned(r, 4096, 64);
    const size_t asize = mi_usable_size(s);
    void* t = mi_realloc_aligned(s, asize/2 + 16, 64);
    result = result && (t != NULL && mi_usable_size(t) < asize - asize/8 && ((uintptr_t)t % 64) == 0);
    mi_free(t);
  };

  CHECK_BODY("realloc-shrink-huge") {
    const size_t size = 8*MI_MiB;
    uint8_t* p = (uint8_t*)mi_malloc(size);
    memset(p, 1, size);
    const size_t half = mi_usable_size(p)/2 + 1;      // (the usable size can be larger with guarded sampling)
    uint8_t* q = (uint8_t*)mi_realloc(p, half);       // huge and at least half: stays in place and resets the tail
    #if defined(__wasi__) || defined(__EMSCRIPTEN__)
    const bool in_place = false;                        // unless the OS cannot reset memory
    #else
    const bool in_place = true;
    #endif
    result = ((q == p) == in_place && q[0] == 1 && q[half - 1] == 1);
    uint8_t* volatile qv = q;                           // hide the alloc_size of `q` from fortified `memset`
    memset(qv, 2, mi_usable_size(q));                   // the tail stays accessible
    uint8_t* r = (uint8_t*)mi_realloc(q, size/8);      // less than half: copies
    result = result && (r != NULL && r != q && r[0] == 2 && r[size/8 - 1] == 2);
    mi_free(r);
  };

  CHECK_BODY("realloc-shrink-os") {  // an OS singleton has no reservation from rounding up its OS size, so it copies when shrinking much
    const size_t size = mi_arena_max_object_size() + MI_MiB + 1;
    uint8_t* p = (uint8_t*)mi_malloc(size);
    result = (p != NULL);
    if (result) { p[0] = 1; }
    uint8_t* q = (result ? (uint8_t*)mi_realloc(p, MI_MiB) : NULL);
    result = result && (q != NULL && q != p && q[0] == 1);
    mi_free(q != NULL ? q : p);
  };

  CHECK_BODY("realloc-grow-huge") {  // huge blocks may grow in place
    size_t size = 8*MI_MiB;
    uint8_t* p = (uint8_t*)mi_malloc_aligned(size, 64);
    result = (p != NULL);
    if (result) { memset(p, 1, size); }  // stay within the requested size (for FORTIFY_SOURCE)
    for (int i = 0; i < 8 && result; i++) {
      const size_t newsize = size + size/4 + 1;
      uint8_t* q = (uint8_t*)(i%2==0 ? mi_rezalloc(p, size, newsize) : mi_rezalloc_aligned(p, size, newsize, 64));
      result = (q != NULL && mi_usable_size(q) >= newsize && ((uintptr_t)q % 64) == 0 &&
                mem_has_vals(q, size, 1) && mem_is_zero(q + size, newsize - size));
      if (q != NULL) { memset(q, 1, newsize); p = q; size = newsize; }
    }
    mi_free(p);
  };

  CHECK_BODY("realloc-grow-overaligned") {  // small over-aligned blocks are in a singleton page and may grow in place
    const size_t align = 4*MI_MiB;
    uint8_t* p = (uint8_t*)mi_malloc_aligned(100, align);
    result = (p != NULL);
    if (result) { memset(p, 1, 100); }
    for (size_t newsize = 1000; newsize <= 1000*1000 && result; newsize *= 10) {
      uint8_t* q = (uint8_t*)mi_rezalloc_aligned(p, 100, newsize, align);
      result = (q != NULL && mi_usable_size(q) >= newsize && ((uintptr_t)q % align) == 0 &&
                mem_has_vals(q, 100, 1) && mem_is_zero(q + 100, mi_usable_size(q) - 100));
      if (q != NULL) { p = q; }
    }
    mi_free(p);
  };

  CHECK_BODY("realloc-grow-reserve") {  // reserved blocks grow in place (and in secure mode move their end guard page)
    const size_t size = 8*MI_MiB;
    uint8_t* p = (uint8_t*)mi_malloc_reserve(size, 8*size);
    result = (p != NULL);
    if (result) { memset(p, 1, size); }
    for (size_t newsize = 2*size; newsize <= 8*size && result; newsize *= 2) {
      uint8_t* q = (uint8_t*)mi_realloc(p, newsize);
      result = (q != NULL && mem_has_vals(q, newsize/2, 1));
      #if !MI_CHERI && !MI_TRACK_ASAN && !MI_TRACK_VALGRIND && !MI_TRACK_ETW && !defined(__wasi__) && !defined(__EMSCRIPTEN__)
      result = result && (q == p);
      #endif
      if (q != NULL) { memset(q, 1, newsize); p = q; }  // also writes where the previous end guard page was
    }
    mi_free(p);
  };

  #if !MI_CHERI && !MI_TRACK_ENABLED && MI_DEBUG < 3 && !defined(__wasi__) && !defined(__EMSCRIPTEN__)  // (full debug checks the zero part)
  CHECK_BODY("rezalloc-grow-reserve-untouched") {  // growing in place does not touch the already zero extended part
    const size_t size = 128*MI_MiB;
    uint8_t* p = (uint8_t*)mi_malloc_reserve(MI_MiB, size);
    result = (p != NULL);
    if (result) { memset(p, 1, MI_MiB); }
    size_t rss_before = 0, rss_after = 0;
    mi_process_info(NULL, NULL, NULL, &rss_before, NULL, NULL, NULL, NULL);
    uint8_t* q = (uint8_t*)mi_rezalloc(p, MI_MiB, size);
    mi_process_info(NULL, NULL, NULL, &rss_after, NULL, NULL, NULL, NULL);
    result = result && (q != NULL && mi_addr(q) == mi_addr(p) &&
                        mem_has_vals(q, MI_MiB, 1) && q[MI_MiB] == 0 && q[size/2] == 0 && q[size-1] == 0);
    #if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)  // (elsewhere the rss is the committed size)
    result = result && (rss_after < rss_before + size/2);
    #endif
    mi_free(q);
  };
  #endif

  CHECK_BODY("realloc-reserve-small") {  // small blocks in a reserved singleton grow and shrink in place (keeping the reservation)
    static const size_t sizes[] = { 1000, 4*MI_MiB, 1, 32*MI_MiB, 100, 48*MI_MiB, 8 };
    const size_t nsizes = sizeof(sizes)/sizeof(sizes[0]);
    for (size_t start = 0; start <= MI_MiB && result; start += MI_MiB) {  // from a small and a huge initial size
      size_t size = (start == 0 ? 8 : start);
      uint8_t* p = (uint8_t*)mi_malloc_reserve(size, 64*MI_MiB);
      result = (p != NULL && mi_usable_size(p) >= size);
      if (result) { memset(p, 1, size); }
      for (size_t i = 0; i < nsizes && result; i++) {
        const size_t newsize = sizes[i];
        uint8_t* q = (uint8_t*)mi_realloc(p, newsize);
        result = (q != NULL && mi_usable_size(q) >= newsize && mem_has_vals(q, (size < newsize ? size : newsize), 1));
        #if !MI_CHERI && !MI_TRACK_ASAN && !MI_TRACK_VALGRIND && !MI_TRACK_ETW && !defined(__wasi__) && !defined(__EMSCRIPTEN__)
        result = result && (mi_addr(q) == mi_addr(p));  // (a tagged block is untagged once it grows huge)
        #endif
        if (q != NULL) { memset(q, 1, newsize); p = q; size = newsize; }
      }
      mi_free_sized(p, size);  // can be freed as a small block
    }
  };

  CHECK_BODY("realloc-reserve-free-small") {  // a reserved block shrunk to a small size can be freed with `mi_free_small`
    for (size_t start = 0; start <= MI_MiB && result; start += MI_MiB) {
      uint8_t* p = (uint8_t*)mi_malloc_reserve(start, MI_GiB);
      result = (p != NULL);
      if (result) { memset(p, 1, start); }
      uint8_t* q = (uint8_t*)mi_realloc(p, 100);
      result = result && (q != NULL && mi_usable_size(q) >= 100 && mem_has_vals(q, (start < 100 ? start : 100), 1));
      #if !MI_CHERI && !MI_TRACK_ASAN && !MI_TRACK_VALGRIND && !MI_TRACK_ETW && !defined(__wasi__) && !defined(__EMSCRIPTEN__)
      result = result && (q == p);
      #endif
      mi_free_small(q);
    }
  };

  CHECK_BODY("realloc-reserve-memtag") {  // a reserved block in OS memory or arena slices grows in place, keeping its memory tag until it is huge
    const size_t reserve = (mi_arena_max_object_size()/2 < 16*MI_MiB ? mi_arena_max_object_size()/2 : 16*MI_MiB);  // fits in an arena
    const size_t huge = reserve/2;
    mi_arena_id_t arena_id = NULL;
    result = (0 == mi_reserve_os_memory_ex(test_arena_size(), false /* commit */, false /* allow large */, true /* exclusive */, &arena_id));
    for (int i = 0; i < 2 && result; i++) {
      mi_heap_t* const heap = (i == 0 ? mi_heap_new() : mi_heap_new_in_arena(arena_id));  // the OS is not allowed in an exclusive arena
      uint8_t* const p = (heap != NULL ? (uint8_t*)mi_heap_malloc_reserve(heap, 1000, reserve) : NULL);
      result = (p != NULL);
      if (result) { memset(p, 1, 1000); }
      uint8_t* const q = (result ? (uint8_t*)mi_heap_realloc(heap, p, 32*MI_KiB) : NULL);   // stays tagged
      result = result && (q != NULL && mem_has_vals(q, 1000, 1));
      if (result) { memset(q, 2, 32*MI_KiB); }
      uint8_t* const r = (result ? (uint8_t*)mi_heap_realloc(heap, q, huge) : NULL);   // huge and untagged
      result = result && (r != NULL && mem_has_vals(r, 32*MI_KiB, 2) && mi_ptr_memtag(r) == 0);
      if (result) { memset(r, 3, huge); }
      #if !MI_CHERI && !MI_TRACK_ASAN && !MI_TRACK_VALGRIND && !MI_TRACK_ETW && !defined(__wasi__) && !defined(__EMSCRIPTEN__)
      result = result && (q == p && mi_addr(r) == mi_addr(p));
      #endif
      mi_free(r != NULL ? r : (q != NULL ? q : p));
      if (heap != NULL) { mi_heap_delete(heap); }
    }
  };

  #if (MI_SIZE_SIZE > 4)
  CHECK_BODY("arena-exclusive-any-bin") {  // small pages can use the free tail of a huge object in an exclusive arena as a last resort
    const size_t chunk = MI_ARENA_CHUNK_SIZE;
    const size_t huge_size = chunk + chunk/4;  // spans two chunks with a mostly free tail chunk
    mi_arena_id_t arena_id = NULL;
    result = (0 == mi_reserve_os_memory_ex(4*chunk, false /* commit */, false /* allow large */, true /* exclusive */, &arena_id));
    mi_heap_t* const heap = (result ? mi_heap_new_in_arena(arena_id) : NULL);
    void* const huge = (heap != NULL ? mi_heap_malloc(heap, huge_size) : NULL);
    result = (huge != NULL);
    if (result) {
      size_t arena_size = 0;
      const mi_addr_t arena_start = mi_addr(mi_arena_area(arena_id, &arena_size));
      const mi_addr_t tail_start = mi_addr(huge) + huge_size;
      const mi_addr_t tail_end = arena_start + ((tail_start - arena_start)/chunk + 1)*chunk;
      bool in_tail = false;
      for (size_t i = 0; !in_tail && i < 4*chunk/MI_KiB; i++) {  // fill the arena until we allocate in the tail (comparing addresses without memory tags)
        void* const p = mi_heap_malloc(heap, MI_KiB);
        if (p == NULL) break;
        in_tail = (mi_addr(p) >= tail_start && mi_addr(p) < tail_end);
      }
      result = in_tail;
    }
    if (heap != NULL) { mi_heap_destroy(heap); }
  };
  #endif

  CHECK_BODY("expand-in-place") {  // expand succeeds whenever a realloc stays in place (and keeps `mi_free_sized` valid)
    uint8_t* const p = (uint8_t*)mi_malloc_reserve(1000, 16*MI_MiB);
    result = (p != NULL);
    if (result) { memset(p, 1, 1000); }
    #if !MI_CHERI && !MI_TRACK_ASAN && !MI_TRACK_VALGRIND && !MI_TRACK_ETW && !defined(__wasi__) && !defined(__EMSCRIPTEN__)
    uint8_t* const e = (result ? (uint8_t*)mi_expand(p, 32*MI_KiB) : NULL);  // (write through `e` as `p` has size 1000 for fortify)
    result = result && (e == p && mi_usable_size(e) >= 32*MI_KiB && mem_has_vals(e, 1000, 1));
    if (result) { memset(e, 2, 32*MI_KiB); }
    uint8_t* const q = (result ? (uint8_t*)mi_expand(e, 8*MI_MiB) : NULL);  // fails if tagged (as the block is untagged once huge)
    result = result && (q == NULL ? mi_ptr_memtag(p) != 0 : q == p && mi_usable_size(q) >= 8*MI_MiB && mem_has_vals(q, 32*MI_KiB, 2));
    #endif
    result = result && (mi_expand(p, 8) == p);  // a reserved block can be freed by `mi_free_small`
    if (p != NULL) { mi_free_sized(p, 8); }
    mi_heap_t* const heap = mi_heap_new();
    mi_theap_t* const theap = (heap == NULL ? NULL : mi_heap_get_theap(heap));
    if (theap != NULL) { mi_theap_guarded_set_sample_rate(theap, 0, 0); }  // a guarded block can be a singleton (which can be freed by `mi_free_small`)
    uint8_t* const r = (theap == NULL ? NULL : (uint8_t*)mi_theap_malloc(theap, 2*MI_SMALL_MAX_OBJ_SIZE));  // not in a small page
    result = result && (r != NULL && mi_expand(r, 8) == NULL && mi_expand(r, MI_SMALL_MAX_OBJ_SIZE) == r);
    mi_free(r);
    if (heap != NULL) { mi_heap_delete(heap); }
  };

  CHECK_BODY("realloc-grow-shrink") {  // interleaved blocks grow and shrink between small, arena, OS reserved, extended, and remapped memory
    const long threshold = mi_option_get(mi_option_remap_threshold);
    const long os_extend = mi_option_get(mi_option_os_extend);
    mi_option_set(mi_option_remap_threshold, 1024);  // 1 MiB (in KiB) to move to OS memory early
    static const struct { size_t size; size_t align; bool zero; } steps[] = {
      { 8, 0, false }, { 1000, 0, true }, { 100*1024, 4096, false },                     // small, medium (aligned)
      { 600*1024, 0, false }, { 900*1024, 0, true },                                     // arena singleton grows in place
      { 3*MI_MiB/2, 0, false }, { 5*MI_MiB/2, 0, true }, { 5*MI_MiB, 0, false },          // to OS memory reserving twice the size, grow within it, and past it (extend or remap)
      { 8*MI_MiB, 0, false }, { 6*MI_MiB, 0, false }, { 19*MI_MiB/2, 0, true },          // shrink in place (resetting the tail) and grow back
      { 20*MI_MiB, 4096, false },                                                        // extend or remap (aligned)
      { 8*MI_MiB, 4096, false }, { 12*MI_MiB, 0, true },                                 // shrink to the arena (aligned), and move to OS memory again
      { 64, 0, false }, { 3*MI_MiB/2, 0, true }, { 100*1024, 0, false }, { 100, 4096, true }, { 48, 0, false }  // from huge to small and back
    };
    const size_t count = sizeof(steps)/sizeof(steps[0]);
    for (long extend = 1; extend >= 0 && result; extend--) {  // without extending OS memory, growing past a reservation moves (and remaps)
      mi_option_set(mi_option_os_extend, extend);
      struct { uint8_t* p; size_t size; size_t align; } blocks[3] = { { NULL, 0, 0 } };
      const size_t n = sizeof(blocks)/sizeof(blocks[0]);
      for (size_t step = 0; step < count + n - 1 && result; step++) {
        for (size_t i = 0; i < n && result; i++) {
          if (step < i || step - i >= count) continue;  // staggered so neighbouring blocks have different sizes
          uint8_t* const p = blocks[i].p;
          const size_t size = blocks[i].size;
          const size_t newsize = steps[step - i].size;
          const size_t align = steps[step - i].align;
          const bool zero = steps[step - i].zero;
          uint8_t* const q = (uint8_t*)(align == 0 ? (zero ? mi_rezalloc_sized(p, size, newsize) : mi_realloc(p, newsize))
                                                   : (zero ? mi_rezalloc_aligned_sized(p, size, newsize, align) : mi_realloc_aligned(p, newsize, align)));
          const size_t keep = (size < newsize ? size : newsize);
          result = (q != NULL && mi_usable_size(q) >= newsize && (align == 0 || (uintptr_t)q % align == 0) &&
                    mem_chunks(q, 0, keep, (uint8_t)i, false) && (!zero || mem_is_zero(q + keep, newsize - keep)));
          if (q != NULL) {
            mem_chunks(q, keep, newsize, (uint8_t)i, true);
            blocks[i].p = q; blocks[i].size = newsize; blocks[i].align = align;
          }
        }
      }
      for (size_t i = 0; i < n; i++) {  // a block shrunk to a small size must be freeable as a small block (in a small page or a reserved singleton)
        if (blocks[i].align == 0) { mi_free_sized(blocks[i].p, blocks[i].size); }
                             else { mi_free_sized_aligned(blocks[i].p, blocks[i].size, blocks[i].align); }
      }
    }
    mi_option_set(mi_option_os_extend, os_extend);
    mi_option_set(mi_option_remap_threshold, threshold);
  };

  CHECK_BODY("reallocarray-null-sizezero") {
    void* p = mi_reallocarray(NULL,0,16);  // issue #574
    result = (p != NULL && errno == 0);
    mi_free(p);
  };

  CHECK_BODY("reallocarray-overflow") {
    uint8_t* p = (uint8_t*)mi_malloc(32);
    if (p == NULL) { result = false; }
    else {
      memset(p, 0x5A, 32);
      errno = 0;
      void* q = mi_reallocarray(p, SIZE_MAX / 2 + 1, 2);
      result = (q == NULL && errno == ENOMEM && mem_has_vals(p, 32, 0x5A));
      mi_free(q == NULL ? p : q);
    }
  };

  CHECK_BODY("reallocarr-grow") {
    void* p = mi_malloc(32);
    if (p == NULL) { result = false; }
    else {
      memset(p, 0x5A, 32);
      int err = mi_reallocarr(&p, 64, 2);
      result = (err == 0 && mi_usable_size(p) >= 128 && mem_has_vals((uint8_t*)p, 32, 0x5A));
      mi_free(p);
    }
  };

  CHECK_BODY("reallocarr-zero-count") {
    void* p = mi_malloc(32);
    if (p == NULL) { result = false; }
    else {
      int err = mi_reallocarr(&p, 0, 2);
      result = (err == 0 && p == NULL);
      mi_free(p);
    }
  };

  CHECK_BODY("reallocarr-zero-size") {
    void* p = mi_malloc(32);
    if (p == NULL) { result = false; }
    else {
      int err = mi_reallocarr(&p, 2, 0);
      result = (err == 0 && p == NULL);
      mi_free(p);
    }
  };

  CHECK_BODY("realloc-other-heap") {
    mi_heap_t* heap = mi_heap_new();
    uint8_t* p = (heap == NULL ? NULL : (uint8_t*)mi_heap_realloc_aligned(heap, NULL, 100, 64));
    result = (p != NULL);
    if (result) {
      p[0] = 42;
      result = (mi_realloc_aligned(p, 100, 64) == NULL && errno == EINVAL &&
                mi_realloc(p, 4096) == NULL && errno == EINVAL && p[0] == 42);
    }
    if (heap != NULL) { mi_heap_destroy(heap); }
  };

  CHECK_BODY("reallocarr-overflow") {
    void* p = mi_malloc(32);
    if (p == NULL) { result = false; }
    else {
      memset(p, 0x5A, 32);
      void* original = p;
      int err = mi_reallocarr(&p, SIZE_MAX / 2 + 1, 2);
      result = (err == EOVERFLOW && p == original && mem_has_vals((uint8_t*)p, 32, 0x5A));
      mi_free(original);
    }
  };

  CHECK_BODY("realloc-guarded") {      // issue #1304
 	  void* shared_ptr = NULL;
    for (int iterations = 0; iterations < MI_TEST_ITERS(64); ++iterations) {
      for (int i = 0; i < 1024; ++i) {
        shared_ptr = mi_realloc(shared_ptr, i * 64);
      }
    }
    mi_free(shared_ptr);
  }

  // ---------------------------------------------------
  // Small allocations
  // ---------------------------------------------------
  CHECK_BODY("guarded-api-small-free") {
    mi_heap_t* heap = mi_heap_new();
    mi_theap_t* theap = (heap == NULL ? NULL : mi_heap_get_theap(heap));
    if (theap == NULL) { result = false; }
    else {
      void* blocks[128];
      mi_theap_guarded_set_size_bound(theap, 0, MI_SMALL_SIZE_MAX);
      mi_theap_guarded_set_sample_rate(theap, 1, 1);
      for (size_t i = 0; i < 128; i++) {
        blocks[i] = mi_theap_malloc(theap, MI_SMALL_SIZE_MAX);
        if (blocks[i] == NULL) { result = false; }
        else { memset(blocks[i], 0x5A, MI_SMALL_SIZE_MAX); }
      }
      mi_theap_guarded_set_sample_rate(theap, 0, 0);
      for (size_t i = 0; i < 128; i++) {
        if (i % 2 == 0) { mi_free_small(blocks[i]); }
        else { mi_free_sized(blocks[i], MI_SMALL_SIZE_MAX); }
      }
    }
    if (heap != NULL) { mi_heap_delete(heap); }
  }

  CHECK_BODY("free_small1") {
    for(size_t n = 1; n < MI_SMALL_SIZE_MAX; n *=2) {
      const size_t size = n*sizeof(int);
      int* p = (int*)mi_zalloc(size);
      p[n-1] = 42;
      mi_free_sized(p,size);
    }
  }

  CHECK_BODY("free_small2") {
    for(size_t n = 1; n < MI_SMALL_SIZE_MAX; n *=2) {
      const size_t size = n*sizeof(int);
      int* p = (int*)mi_zalloc(size);
      p[n-1] = 42;
      p = (int*)mi_rezalloc(p, size, size + MI_SMALL_SIZE_MAX);
      mi_free_sized(p,size + MI_SMALL_SIZE_MAX);
    }
  }

  CHECK_BODY("free_small3") {
    for(size_t n = 1; n < MI_SMALL_SIZE_MAX/sizeof(int); n *=2) {
      const size_t size = n*sizeof(int);
      int* p = (int*)mi_zalloc_small(size);
      p[n-1] = 42;
      mi_free_small(p);
    }
  }

  CHECK_BODY("free_small_null") {  // the nullable variants accept NULL
    mi_free_small(NULL);
    mi_free_small_local(NULL);
    result = (errno == 0);
  }

  CHECK_BODY("free_small4") {
    for(size_t n = 1; n < MI_SMALL_SIZE_MAX/sizeof(int); n *=2) {
      const size_t size = n*sizeof(int);
      int* p = (int*)mi_zalloc_small(size);
      p[n-1] = 42;
      mi_free(p);
    }
  }
  // ---------------------------------------------------
  // Returned block sizes
  // ---------------------------------------------------
  CHECK_BODY("umalloc1") {
    for(size_t size = 0; size <= 32*MI_MiB; size = (size==0 ? 1 : 2*size) ) {
      size_t bsize;
      void* p = mi_umalloc(size,&bsize);
      result = result && (bsize >= size && bsize == mi_usable_size(p));
      size_t pre_size;
      size_t post_size;
      p = mi_urealloc(p, size + 1024, &pre_size, &post_size);
      result = result && (pre_size == bsize && post_size >= size + 1024 && post_size == mi_usable_size(p));
      size_t fsize;
      mi_ufree(p,&fsize);
      result = result && (fsize == post_size);
    }
  }
  CHECK_BODY("umalloc-aligned") {
    for (size_t align = 1; result && align <= 4*MI_MiB; align *= 4) {
      for (size_t size = 1; result && size <= MI_MiB; size = 3*size + 1) {
        size_t psize = 0;
        void* p = mi_umalloc_aligned(size, align, &psize);
        result = (p != NULL && psize >= size && psize == mi_usable_size(p));
        memset(p, 0x5A, psize);  // the full usable size must be writable
        size_t qsize = 0;
        void* q = mi_uzalloc_aligned(size, align, &qsize);
        result = result && (q != NULL && qsize == mi_usable_size(q));
        size_t pre = 0, post = 0;
        q = mi_urealloc(q, size/2 + 1, &pre, &post);
        result = result && (pre == qsize && post == mi_usable_size(q));
        size_t apre = 0, apost = 0;
        q = mi_urealloc_aligned(q, 2*size, align, &apre, &apost);
        result = result && (q != NULL && ((uintptr_t)q % align) == 0 && apre == post && apost >= 2*size && apost == mi_usable_size(q));
        post = apost;
        size_t fsize = 0;
        mi_ufree(p, &fsize);
        result = result && (fsize == psize);
        mi_ufree(q, &fsize);
        result = result && (fsize == post);
      }
    }
  }
  CHECK_BODY("good-size") {
    mi_heap_t* heap = mi_heap_new();
    mi_theap_t* theap = (heap == NULL ? NULL : mi_heap_get_theap(heap));
    if (theap == NULL) { result = false; }
    else {
      mi_theap_guarded_set_sample_rate(theap, 0, 0);  // guarded blocks have a different block size
      for (size_t size = 1; result && size <= 64*MI_MiB; size = (size*5)/4 + 1) {
        const size_t gsize = mi_good_size(size);
        void* p = mi_theap_malloc(theap, size);
        void* q = mi_theap_malloc(theap, gsize);
        // the good size fits in the same block, and is exactly its usable size
        result = (gsize >= size && mi_allocated_size(q) == mi_allocated_size(p) && mi_usable_size(q) == gsize);
        mi_free(p);
        mi_free(q);
      }
      mi_heap_delete(heap);
    }
  }
  CHECK_BODY("ucalloc-nomem") {
    size_t bsize = 42;
    void* p = mi_ucalloc(SIZE_MAX/4, 4, &bsize);
    result = (p == NULL && bsize == 42);
  }

  #if (MI_SIZE_SIZE > 4)
  CHECK_BODY("arena_reserve") {
    result = (0==mi_reserve_os_memory(16*MI_GiB,false,true));
  }

  #if TEST_ARENAS // normally disabled as it takes long and consumes a lot of memory
  CHECK_BODY("arena_reserve_child") {
    // With the following setup, the arena size is 24 GiB and the total
    // allocation requires over 16 GiB. mimalloc arena internally creates
    // child arenas once the arena size is over 16 GiB so this test will
    // trigger the creation and access to child arenas to ensure the arena
    // traversal and space accounting works as expected.
    const size_t arena_size = 24 * MI_GiB;
    const size_t allocation_size = 63 * MI_MiB;
    const size_t allocation_count = 272;
    const size_t alignment = mi_arena_min_alignment();

    mi_arena_id_t arena_id = NULL;
    bool ok = (0==mi_reserve_os_memory_ex(arena_size,false /* commit */,false /* allow large */,
                                 true /* exclusive */, &arena_id));
    if (!ok) {
      fprintf(stderr, "failed to register the 24 GiB arena\n");
      ok = true; // don't fail the test on small machines
    }
    else {
      mi_heap_t* heap = mi_heap_new_in_arena(arena_id);
      for (size_t i = 0; i < allocation_count && ok; i++) {
        void* p = mi_heap_malloc(heap, allocation_size);
        if (p == NULL) {
          fprintf(stderr, "allocation %zu failed after %zu MiB; child arena was not used\n", i, i * allocation_size / MI_MiB);
          ok = false;
        }
        if (!mi_arena_contains(arena_id, p)) {
          fprintf(stderr, "allocation %zu came from outside the requested arena\n", i);
          ok = false;
        }
      }
      fprintf(stderr, "allocated %zu MiB from the parent arena and its children\n", allocation_count * allocation_size / MI_MiB);
      mi_heap_destroy(heap);
    }
    // mi_arena_destroy(arena_id);
    result = ok;
  }
  #endif
  #endif


  // ---------------------------------------------------
  // C++
  // ---------------------------------------------------

  #if defined(__cplusplus) && !defined(_MSC_VER)
  CHECK_BODY("c++ new-handler") {
    std::set_new_handler([]{ throw std::bad_alloc(); });
    void* p = mi_new_nothrow(SIZE_MAX/2);
    result = (p==NULL);
  }
  CHECK_BODY("c++ new handler2") {
    try {
      void* p = mi_new_n(SIZE_MAX/2, 4);
      (void)(p);
      result = false;
    }
    catch(const std::bad_alloc&) {
      result = true;
    }
  }
  CHECK_BODY("c++ new-handler aligned") {  // the handler is called on failure and `std::bad_alloc` thrown once the size cannot be retried
    static int calls; calls = 0;
    std::new_handler prev = std::set_new_handler([]{ calls++; });
    mi_heap_t* heap = mi_heap_new();
    int caught = 0;
    try { (void)mi_new_aligned(SIZE_MAX, 64); } catch(const std::bad_alloc&) { caught++; }
    try { (void)mi_heap_alloc_new_aligned(heap, SIZE_MAX, 64); } catch(const std::bad_alloc&) { caught++; }
    mi_heap_delete(heap);
    std::set_new_handler(prev);
    result = (caught==2 && calls==2);
  }
  #endif

  CHECK_BODY("stats-json-exact-buffer") {  // the output fits exactly in a buffer of its length + 1
    // (allocate the buffer up front as allocations change the statistics, and retry as the process info can change between calls)
    char* const json = mi_stats_get_json(0, NULL);
    const size_t bufsize = (json == NULL ? 0 : 2*strlen(json));
    mi_free(json);
    char* const buf = (char*)mi_malloc(bufsize);
    bool exact = false;
    for (int i = 0; i < 100 && !exact && buf != NULL && mi_stats_get_json(bufsize, buf) == buf; i++) {
      const size_t len = strlen(buf);
      exact = (mi_stats_get_json(len + 1, buf) == buf && strlen(buf) == len);
    }
    mi_free(buf);
    result = exact;
  }

  // ---------------------------------------------------
  // Heaps
  // ---------------------------------------------------

  CHECK_BODY("heap-os1") {
    // @zoxc opus bug #2.
    mi_heap_t* h = mi_heap_new();
    void* p = mi_heap_malloc_aligned(h, 1<<20, 2<<20);   // forced OS allocation
    mi_heap_delete(h);
    mi_free(p);                                          // SIGSEGV
  }

  CHECK_BODY("heap-os2") {
    // @zoxc opus bug #3.
    mi_collect(true);
    mi_stats_t_decl(stats0);
    mi_stats_get(&stats0);

    mi_heap_t* h = mi_heap_new();
    long failed = 0;
    for(int i = 0; i < 10; i++) {
      int* p = (int*)mi_heap_malloc_aligned(h, 1<<20, 2<<20);   // forced OS allocation
      if (p==NULL) {
        failed++;
      }
      else {
        p[0] = 42;
      }
    }
    mi_heap_destroy(h);

    mi_collect(true);
    mi_stats_t_decl(stats1);
    mi_stats_get(&stats1);
    result = (stats0.pages.current == stats1.pages.current);
    if (!result) {
      fprintf(stderr, "heap-os2: pages: %ld != %ld (failed: %ld)\n", (long)stats0.pages.current, (long)stats1.pages.current, failed);
    }
  }

  CHECK_BODY("heap-destroy-os-pages") {   // regular OS-backed owned pages must not be orphaned on heap destroy
    mi_collect(true);
    mi_stats_t_decl(stats0);
    mi_stats_get(&stats0);
    mi_option_set(mi_option_disallow_arena_alloc, 1);   // force all pages to be OS allocated
    mi_heap_t* h = mi_heap_new();
    bool allocated = true;
    for (int i = 0; i < 1000; i++) {  // owned OS-backed pages with live blocks
      if (mi_heap_malloc(h, 48) == NULL) { allocated = false; }
    }
    mi_heap_destroy(h);
    mi_option_set(mi_option_disallow_arena_alloc, 0);
    mi_collect(true);
    mi_stats_t_decl(stats1);
    mi_stats_get(&stats1);
    result = allocated && (stats0.pages.current == stats1.pages.current);  // orphaned if destroy missed the owned OS pages
  }

  #define NHEAPS (1000)
  CHECK_BODY("heap-many") {    // check creating many heaps and threadlocals, see issue #1358
    mi_heap_t* heaps[NHEAPS];
    for (size_t i = 0; i < NHEAPS; i++) {
      heaps[i] = mi_heap_new();
      if (heaps[i] == NULL) { result = false; break; };
      if (mi_heap_malloc(heaps[i], 32) == NULL) { result = false; break; }
    }
    for (size_t i = 0; i < NHEAPS; i++) {
      mi_heap_destroy(heaps[i]);
    }
  }

  CHECK_BODY("subproc-destroy-keeps-thread-locals") {  // destroying another subproc must not release the caller's thread locals or the fast key
    mi_heap_t* const h2 = mi_heap_new();
    mi_theap_t* const t2 = mi_heap_get_theap(h2);
    mi_theap_t* const tmain = mi_heap_get_theap(mi_heap_main());
    mi_subproc_destroy(mi_subproc_new());
    mi_heap_t* const h3 = mi_heap_new();
    mi_theap_t* const t3 = mi_heap_get_theap(h3);
    mi_subproc_destroy(mi_subproc_new());
    mi_heap_t* const h4 = mi_heap_new();
    mi_theap_t* const t4 = mi_heap_get_theap(h4);
    result = (t2!=NULL && t3!=NULL && t4!=NULL && t2!=t3 && t3!=t4);
    for (int i = 0; i < 100 && result; i++) {
      result = (mi_heap_get_theap(h2)==t2 && mi_heap_get_theap(h3)==t3 && mi_heap_get_theap(h4)==t4 && mi_heap_get_theap(mi_heap_main())==tmain);
    }
    mi_heap_delete(h4);
    mi_heap_delete(h3);
    mi_heap_delete(h2);
  }
  CHECK_BODY("theap-get-heap") {
    mi_heap_t* const heap = mi_heap_new();
    result = (mi_theap_get_heap(mi_heap_get_theap(heap)) == heap &&
              mi_theap_get_heap(mi_theap_get_default()) == mi_heap_main() &&
              mi_theap_get_heap(NULL) == NULL);
    mi_heap_delete(heap);
  }
  CHECK_THREADS_BODY("heap-destroy-xthread-free") {   // destroy a heap with live blocks and pending cross-thread frees
    result = test_heap_destroy_xthread_free();
  }
  CHECK_THREADS_BODY("heap-destroy-stale-theap") {    // a thread's cached theap must not survive the destroy of its heap
    result = test_heap_destroy_stale_theap();
  }
  CHECK_THREADS_BODY("thread-done-no-reinit") {      // allocation after `mi_thread_done` (e.g. in thread-local destructors) must not re-initialize the thread
    result = test_thread_done_no_reinit();
  }
  CHECK_THREADS_BODY("collect-fresh-thread") {       // `mi_collect` on a thread without a theap still purges the arenas
    result = test_collect_fresh_thread();
  }
  CHECK_THREADS_BODY("subproc-destroy-subarenas") {  // destroying a sub-process with an OS area > 16 GiB (split in sub-arenas)
    result = test_subproc_destroy_subarenas();
  }
  CHECK_THREADS_BODY("thread-heap-release") {        // after `mi_thread_heap_release` a thread can still free but no longer allocate in the heap
    result = test_thread_heap_release();
  }
  CHECK_THREADS_BODY("heap-delete-concurrent-free") { // delete a heap while other threads free its blocks
    result = test_heap_delete_concurrent_free();
  }

  //CHECK("theap_destroy", test_theap1());
  //CHECK("theap_delete", test_theap2());
  //CHECK("theap_arena_destroy", test_theap_arena_destroy());
  //CHECK("theap_arena_delete", test_theap_arena_delete());


  // ---------------------------------------------------
  // Threads
  // ---------------------------------------------------
  CHECK_THREADS_BODY("thread_zero_aligned_first") {
    result = mi_run_on_thread(&test_zero_aligned_first);
  }

  CHECK_THREADS_BODY("realloc-first-on-thread") {
    fresh_realloc_block = (uint8_t*)mi_heap_malloc(mi_heap_main(), 64);
    result = (fresh_realloc_block != NULL);
    if (result) {
      fresh_realloc_block[0] = 42;
      result = mi_run_on_thread(&realloc_first_on_thread);
      mi_free(fresh_realloc_block);
    }
  }

  CHECK_THREADS_BODY("realloc-reserve-on-thread") {  // the singleton stays owned (and cannot grow on another thread)
    const long retain = mi_option_get(mi_option_page_full_retain);
    mi_option_set(mi_option_page_full_retain, -1);
    realloc_reserve_heap = mi_heap_new();
    fresh_realloc_block = (uint8_t*)mi_heap_malloc_reserve(realloc_reserve_heap, 1000, 16*MI_MiB);
    result = (fresh_realloc_block != NULL);
    if (result) {
      fresh_realloc_block[0] = 42;
      result = mi_run_on_thread(&realloc_reserve_on_thread);
      mi_free(fresh_realloc_block);
    }
    mi_option_set(mi_option_page_full_retain, retain);
    mi_heap_delete(realloc_reserve_heap);
  }

  #ifdef __cplusplus
  CHECK_THREADS_BODY("thread_new_first") {
    result = mi_run_on_thread(&test_new_first);
  }
  #endif

  //mi_stats_print(NULL);

  // ---------------------------------------------------
  // various
  // ---------------------------------------------------
  #if !MI_TRACK_ASAN && !defined(__wasi__)  // realpath may leak with ASAN enabled (as the ASAN allocator intercepts it), and is not available on WASI
  CHECK_BODY("realpath") {
    char* s = mi_realpath( ".", NULL );
    // printf("realpath: %s\n",s);
    mi_free(s);
  };
  #endif

  CHECK("stl_allocator1", test_stl_allocator1());
  CHECK("stl_allocator2", test_stl_allocator2());
  CHECK("stl_allocator_aligned", test_stl_allocator_aligned());

	//CHECK("stl_theap_allocator1", test_stl_theap_allocator1());
	//CHECK("stl_theap_allocator2", test_stl_theap_allocator2());
	//CHECK("stl_theap_allocator3", test_stl_theap_allocator3());
	//CHECK("stl_theap_allocator4", test_stl_theap_allocator4());

  // ---------------------------------------------------
  // Done
  // ---------------------------------------------------[]
  return print_test_summary();
}

// ---------------------------------------------------
// Larger test functions
// ---------------------------------------------------

/*
bool test_theap1(void) {
  mi_theap_t* theap = mi_theap_new();
  int* p1 = mi_theap_malloc_tp(theap,int);
  int* p2 = mi_theap_malloc_tp(theap,int);
  *p1 = *p2 = 43;
  mi_theap_destroy(theap);
  return true;
}

bool test_theap2(void) {
  mi_theap_t* theap = mi_theap_new();
  int* p1 = mi_theap_malloc_tp(theap,int);
  int* p2 = mi_theap_malloc_tp(theap,int);
  mi_theap_delete(theap);
  *p1 = 42;
  mi_free(p1);
  mi_free(p2);
  return true;
}

bool test_theap_arena_destroy(void) {
  mi_arena_id_t arena_id = NULL;
  if (mi_reserve_os_memory_ex(test_arena_size(), true, false, true, &arena_id) != 0) {
    return false;
  }
  mi_theap_t* theap = mi_theap_new_ex(0, true, arena_id);
  if (theap == NULL) {
    return false;
  }
  mi_theap_destroy(theap);
  return true;
}

bool test_theap_arena_delete(void) {
  mi_arena_id_t arena_id = NULL;
  if (mi_reserve_os_memory_ex(test_arena_size(), true, false, true, &arena_id) != 0) {
    return false;
  }
  mi_theap_t* theap = mi_theap_new_ex(0, true, arena_id);
  if (theap == NULL) {
    return false;
  }
  mi_theap_delete(theap);
  return true;
}
*/
bool test_stl_allocator1(void) {
#ifdef __cplusplus
  std::vector<int, mi_stl_allocator<int> > vec;
  vec.push_back(1);
  vec.pop_back();
  return vec.size() == 0;
#else
  return true;
#endif
}

struct some_struct  { int i; int j; double z; };

bool test_stl_allocator2(void) {
#ifdef __cplusplus
  std::vector<some_struct, mi_stl_allocator<some_struct> > vec;
  vec.push_back(some_struct());
  vec.pop_back();
  return vec.size() == 0;
#else
  return true;
#endif
}

#ifdef __cplusplus
struct alignas(256) some_aligned_struct { char data[768]; };

template<class A> static bool test_stl_alloc_aligned(A alloc) {
  std::vector<some_aligned_struct, A> vec(alloc);
  for (int i = 0; i < 10; i++) {
    vec.push_back(some_aligned_struct());
    if ((uintptr_t)vec.data() % alignof(some_aligned_struct) != 0) return false;
  }
  #if !defined(_MSC_VER)
  try {  // count*size overflows
    some_aligned_struct* p = alloc.allocate(SIZE_MAX/sizeof(some_aligned_struct) + 1);
    alloc.deallocate(p, 0);
    return false;
  }
  catch (const std::bad_alloc&) { }
  #endif
  return true;
}
#endif

bool test_stl_allocator_aligned(void) {
#ifdef __cplusplus
  if (!test_stl_alloc_aligned(mi_stl_allocator<some_aligned_struct>())) return false;
  #ifdef MI_HAS_HEAP_STL_ALLOCATOR
  if (!test_stl_alloc_aligned(mi_heap_stl_allocator<some_aligned_struct>())) return false;
  if (!test_stl_alloc_aligned(mi_heap_destroy_stl_allocator<some_aligned_struct>())) return false;
  #endif
#endif
  return true;
}

/*
bool test_stl_theap_allocator1(void) {
#ifdef __cplusplus
  std::vector<some_struct, mi_theap_stl_allocator<some_struct> > vec;
  vec.push_back(some_struct());
  vec.pop_back();
  return vec.size() == 0;
#else
  return true;
#endif
}

bool test_stl_theap_allocator2(void) {
#ifdef __cplusplus
  std::vector<some_struct, mi_theap_destroy_stl_allocator<some_struct> > vec;
  vec.push_back(some_struct());
  vec.pop_back();
  return vec.size() == 0;
#else
  return true;
#endif
}

bool test_stl_theap_allocator3(void) {
#ifdef __cplusplus
	mi_theap_t* theap = mi_theap_new();
	bool good = false;
	{
		mi_theap_stl_allocator<some_struct> myAlloc(theap);
		std::vector<some_struct, mi_theap_stl_allocator<some_struct> > vec(myAlloc);
		vec.push_back(some_struct());
		vec.pop_back();
		good = vec.size() == 0;
	}
	mi_theap_delete(theap);
  return good;
#else
  return true;
#endif
}

bool test_stl_theap_allocator4(void) {
#ifdef __cplusplus
	mi_theap_t* theap = mi_theap_new();
	bool good = false;
	{
		mi_theap_destroy_stl_allocator<some_struct> myAlloc(theap);
		std::vector<some_struct, mi_theap_destroy_stl_allocator<some_struct> > vec(myAlloc);
		vec.push_back(some_struct());
		vec.pop_back();
		good = vec.size() == 0;
	}
	mi_theap_destroy(theap);
  return good;
#else
  return true;
#endif
}
*/

// ---------------------------------------------------------------------------
// Test a zero size aligned allocation as the very first allocation of a fresh thread.
// ---------------------------------------------------------------------------

static bool test_zero_aligned_first(void) {
  void* p = mi_malloc_aligned(0, 16);     // must be the first mimalloc call on this thread
  bool res = (p != NULL && (uintptr_t)(p) % 16 == 0);
  mi_free(p);
  p = mi_zalloc_aligned(0, 32);
  res = res && (p != NULL && (uintptr_t)(p) % 32 == 0);
  mi_free(p);
  return res;
}


// ---------------------------------------------------------------------------
// Aligned allocation for all size classes and alignments up to 4KiB (including huge blocks).
// Keeps several blocks live so alignment is checked beyond the first block in a page.
// ---------------------------------------------------------------------------

static bool test_aligned_check(size_t size, size_t align, bool zero) {
  void* p[8];
  bool ok = true;
  for (int i = 0; i < 8; i++) {
    p[i] = (zero ? mi_zalloc_aligned(size, align) : mi_malloc_aligned(size, align));
    if (p[i] == NULL || ((uintptr_t)p[i] % align) != 0 || mi_usable_size(p[i]) < size || (zero && !mem_is_zero(p[i], size))) {
      ok = false;
    }
    if (p[i] != NULL) { memset(p[i], 0xAB, size); }
  }
  for (int i = 0; i < 8; i++) {
    mi_free(p[i]);
  }
  return ok;
}

static bool test_aligned_all(void) {
  bool ok = true;
  for (size_t size = 0; size <= 300*1024 && ok; size += MI_TEST_SIZE_STEP(size, (size < 16*1024 ? 8 : 512))) {
    for (size_t align = 8; align <= 4096 && ok; align *= 2) {
      ok = test_aligned_check(size, align, ((size/8) & 1) != 0);
    }
  }
  for (size_t size = 4*1024*1024 - 4096; size <= 4*1024*1024 + 3*4096 && ok; size += MI_TEST_LARGE_STEP) {
    for (size_t align = 8; align <= 4096 && ok; align *= 2) {
      ok = test_aligned_check(size, align, false);
    }
  }
  return ok;
}


#ifdef __cplusplus
static bool test_new_first(void) {
  char* p = (char*)mi_new(20);
  bool res = (p != NULL && (uintptr_t)(p) % 16 == 0);
  mi_free_csize(p,20);
  return res;
}
#endif



// ---------------------------------------------------------------------------
// Heap destroy with blocks that were freed by another thread (and not yet collected).
// The destroyed pages still have live blocks; the pending thread-free block must
// not be reported as "corrupted meta-data in thread-free list".
// ---------------------------------------------------------------------------

static void* xthread_free_block;
static long  xthread_efault_count;

static bool xthread_free_fun(void) {
  mi_free(xthread_free_block);            // pushes onto the thread-free list of a page owned by the main thread
  return true;
}

static void xthread_count_efault(int err, void* arg) {
  (void)arg;
  if (err == EFAULT) { xthread_efault_count++; }
}

static bool test_heap_destroy_xthread_free(void) {
  mi_heap_t* heap = mi_heap_new();
  if (heap == NULL) return false;
  void* live = mi_heap_malloc(heap, 32);  // stays live, so the page is destroyed rather than freed
  xthread_free_block = mi_heap_malloc(heap, 32);
  if (live == NULL || xthread_free_block == NULL) return false;
  if (!mi_run_on_thread(&xthread_free_fun)) return false;

  xthread_efault_count = 0;
  mi_register_error(&xthread_count_efault, NULL);  // the default handler aborts in debug mode
  mi_heap_destroy(heap);
  mi_register_error(NULL, NULL);
  return (xthread_efault_count == 0);
}


// ---------------------------------------------------------------------------
// A thread that last allocated from a heap keeps that theap in its `_mi_theap_cached`.
// If another thread destroys the heap and a new heap is allocated at the same address,
// the stale cached theap must not be used for the new heap (it has `tld==NULL` and its
// pages were destroyed).
// ---------------------------------------------------------------------------

// run `fun(id)` on a fresh thread (see `test_thread_start`)
typedef struct test_worker_s {
  void (*fun)(size_t id);
  size_t id;
} test_worker_t;

typedef struct test_gate_s {
  int step;
  #ifdef _WIN32
  CRITICAL_SECTION   lock;
  CONDITION_VARIABLE cond;
  #else
  pthread_mutex_t    lock;
  pthread_cond_t     cond;
  #endif
} test_gate_t;

#ifdef _WIN32
static void test_gate_init(test_gate_t* g) { g->step = 0; InitializeCriticalSection(&g->lock); InitializeConditionVariable(&g->cond); }
static void test_gate_done(test_gate_t* g) { DeleteCriticalSection(&g->lock); }
static void test_gate_set(test_gate_t* g, int step) {
  EnterCriticalSection(&g->lock); g->step = step; LeaveCriticalSection(&g->lock);
  WakeAllConditionVariable(&g->cond);
}
static void test_gate_wait(test_gate_t* g, int step) {
  EnterCriticalSection(&g->lock);
  while (g->step < step) { SleepConditionVariableCS(&g->cond, &g->lock, INFINITE); }
  LeaveCriticalSection(&g->lock);
}
typedef HANDLE test_thread_t;
static DWORD WINAPI test_thread_entry(LPVOID arg) { const test_worker_t* w = (const test_worker_t*)arg; w->fun(w->id); return 0; }
static bool test_thread_start(test_thread_t* t, const test_worker_t* w) {
  *t = CreateThread(NULL, 0, &test_thread_entry, (LPVOID)w, 0, NULL);
  return (*t != NULL);
}
static void test_thread_join(test_thread_t t) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }
#else
static void test_gate_init(test_gate_t* g) { g->step = 0; pthread_mutex_init(&g->lock, NULL); pthread_cond_init(&g->cond, NULL); }
static void test_gate_done(test_gate_t* g) { pthread_cond_destroy(&g->cond); pthread_mutex_destroy(&g->lock); }
static void test_gate_set(test_gate_t* g, int step) {
  pthread_mutex_lock(&g->lock); g->step = step; pthread_mutex_unlock(&g->lock);
  pthread_cond_broadcast(&g->cond);
}
static void test_gate_wait(test_gate_t* g, int step) {
  pthread_mutex_lock(&g->lock);
  while (g->step < step) { pthread_cond_wait(&g->cond, &g->lock); }
  pthread_mutex_unlock(&g->lock);
}
typedef pthread_t test_thread_t;
static void* test_thread_entry(void* arg) { const test_worker_t* w = (const test_worker_t*)arg; w->fun(w->id); return NULL; }
static bool test_thread_start(test_thread_t* t, const test_worker_t* w) {
  return (pthread_create(t, NULL, &test_thread_entry, (void*)w) == 0);
}
static void test_thread_join(test_thread_t t) { pthread_join(t, NULL); }
#endif

static test_gate_t stale_gate;
static mi_heap_t*  stale_heap;       // published through the gate
static bool        stale_result;

static void stale_theap_worker(size_t id) {
  (void)id;
  void* p = mi_heap_malloc(stale_heap, 16);  // creates this thread's theap of `stale_heap` (may leave the main theap cached)
  mi_free(p);
  p = mi_heap_malloc(stale_heap, 16);        // now `_mi_theap_cached` is this thread's theap of `stale_heap`
  test_gate_set(&stale_gate, 1);
  test_gate_wait(&stale_gate, 2);            // meanwhile: heap destroyed, new heap (likely) at the same address
  void* q = mi_heap_malloc(stale_heap, 16);  // must not use the cached theap of the destroyed heap
  stale_result = (p != NULL && q != NULL && mi_heap_contains(stale_heap, q));
  mi_free(q);
}

#define STALE_MAX_HEAPS (1000)

static bool test_heap_destroy_stale_theap(void) {
  test_gate_init(&stale_gate);
  mi_heap_t* const destroyed = mi_heap_new();
  if (destroyed == NULL) return false;
  stale_heap = destroyed;
  stale_result = false;

  test_thread_t thread;
  const test_worker_t worker = { &stale_theap_worker, 0 };
  if (!test_thread_start(&thread, &worker)) return false;
  test_gate_wait(&stale_gate, 1);
  mi_heap_destroy(destroyed);

  // allocate heaps until one reuses the address of the destroyed heap
  mi_heap_t* heaps[STALE_MAX_HEAPS];
  size_t count = 0;
  bool reused = false;
  while (count < STALE_MAX_HEAPS) {
    mi_heap_t* const heap = mi_heap_new();
    if (heap == NULL) break;
    heaps[count++] = heap;
    if (heap == destroyed) { reused = true; break; }
  }
  if (count == 0) return false;
  stale_heap = heaps[count-1];

  test_gate_set(&stale_gate, 2);
  test_thread_join(thread);
  for (size_t i = 0; i < count; i++) { mi_heap_destroy(heaps[i]); }
  test_gate_done(&stale_gate);

  if (!reused) { fprintf(stderr, "(heap address not reused, inconclusive) "); }
  return stale_result;
}


// ---------------------------------------------------------------------------
// Allocation after `mi_thread_done` must work without re-initializing the thread
// (which would leak as the thread-done hooks may have already run).
// ---------------------------------------------------------------------------

static int64_t current_threads(void) {
  mi_stats_t_decl(stats);
  mi_stats_get(&stats);
  return stats.threads.current;
}

static bool thread_done_no_reinit_fun(void) {
  mi_free(mi_malloc(32));  // ensure the thread is initialized
  mi_heap_t* const other = mi_heap_new();
  if (other == NULL) return false;
  const int64_t threads = current_threads();
  mi_thread_done();
  bool ok = (current_threads() == threads - 1);
  void* p = mi_malloc(64);
  void* q = mi_zalloc_aligned(100, 256);
  void* r = mi_malloc(1000000);
  ok = ok && p != NULL && q != NULL && r != NULL && mem_is_zero(q, 100) && ((uintptr_t)q % 256) == 0;
  mi_heap_t* heap = mi_heap_main();
  void* s = mi_heap_malloc(heap, 32);
  ok = ok && s != NULL;
  ok = ok && mi_heap_malloc(other, 32) == NULL;  // other heaps cannot allocate on a done thread
  mi_free(p); mi_free(q); mi_free(r); mi_free(s);
  ok = ok && (current_threads() == threads - 1);
  mi_thread_init();  // explicit re-initialization is allowed
  ok = ok && (current_threads() == threads);
  void* t = mi_malloc(32);
  ok = ok && t != NULL;
  mi_free(t);
  mi_heap_delete(other);
  return ok;
}

static bool test_thread_done_no_reinit(void) {
  return mi_run_on_thread(&thread_done_no_reinit_fun);
}


// ---------------------------------------------------------------------------
// `mi_collect` on a thread without a theap still purges the arenas
// ---------------------------------------------------------------------------

static int64_t current_arena_purges(void) {
  mi_stats_t_decl(stats);
  mi_stats_get(&stats);
  return stats.arena_purges.total;
}

static bool collect_fresh_thread_fun(void) {
  mi_collect(true);  // the first call into mimalloc on this thread
  return true;
}

static bool test_collect_fresh_thread(void) {
  mi_free(mi_malloc(MI_MiB));  // a huge page; its arena range is scheduled for a delayed purge (by default)
  const int64_t purges = current_arena_purges();
  if (!mi_run_on_thread(&collect_fresh_thread_fun)) return false;
  if (current_arena_purges() > purges) return true;
  mi_collect(true);  // nothing was purged: fail only if there was something to purge
  if (current_arena_purges() > purges) return false;
  fprintf(stderr, "(nothing to purge, inconclusive) ");
  return true;
}


// ---------------------------------------------------------------------------
// An OS area over 16 GiB is split in sub-arenas that live in the OS memory of the parent arena;
// destroying the sub-process must not read the sub-arenas after the parent is freed.
// ---------------------------------------------------------------------------

#if SIZE_MAX > UINT32_MAX
static mi_subproc_id_t subarenas_subproc;

static bool subproc_subarenas_fun(void) {
  mi_subproc_add_current_thread(subarenas_subproc);
  return (mi_reserve_os_memory((size_t)17*MI_GiB, false /* commit */, false /* allow large */) == 0);
}

static bool test_subproc_destroy_subarenas(void) {
  subarenas_subproc = mi_subproc_new();
  const bool reserved = mi_run_on_thread(&subproc_subarenas_fun);
  mi_subproc_destroy(subarenas_subproc);
  if (!reserved) { fprintf(stderr, "(unable to reserve 17 GiB, inconclusive) "); }
  return true;
}
#else
static bool test_subproc_destroy_subarenas(void) { return true; }  // needs a 64-bit address space
#endif


// ---------------------------------------------------------------------------
// After `mi_thread_heap_release` a thread can still free blocks but no longer allocate in the heap
// (and no theap is created again). The blocks can still be freed after the heap is deleted.
// ---------------------------------------------------------------------------

static mi_heap_t* release_heap;
static void*      release_blocks[64];

static bool thread_heap_release_fun(void) {
  for (int i = 0; i < 64; i++) {
    release_blocks[i] = mi_heap_malloc(release_heap, 16 + i);
    if (release_blocks[i] == NULL) return false;
  }
  mi_free(release_blocks[0]); release_blocks[0] = NULL;
  mi_thread_heap_release(release_heap);
  bool ok = (mi_heap_malloc(release_heap, 16) == NULL && mi_heap_malloc(release_heap, 100000) == NULL);
  mi_free(release_blocks[1]); release_blocks[1] = NULL;
  mi_thread_heap_release(release_heap);  // releasing again is allowed
  ok = ok && (mi_heap_malloc(release_heap, 16) == NULL);
  return ok;
}

static bool test_thread_heap_release(void) {
  release_heap = mi_heap_new();
  if (release_heap == NULL) return false;
  mi_thread_heap_release(release_heap);  // never used in this thread
  bool ok = (mi_heap_malloc(release_heap, 16) == NULL);
  ok = ok && mi_run_on_thread(&thread_heap_release_fun);
  mi_heap_delete(release_heap);
  for (int i = 0; i < 64; i++) { mi_free(release_blocks[i]); }
  return ok;
}


// ---------------------------------------------------------------------------
// Delete a heap while other threads concurrently free its blocks. The delete must
// claim each page before moving it, and retry pages briefly owned by a concurrent free.
// ---------------------------------------------------------------------------

#define DELETE_FREE_THREADS (4)
#define DELETE_FREE_BLOCKS  (4096)

static mi_heap_t* delete_free_heap;
static void*      delete_free_blocks[DELETE_FREE_THREADS][DELETE_FREE_BLOCKS];

static void delete_free_alloc_worker(size_t id) {
  for (size_t i = 0; i < DELETE_FREE_BLOCKS; i++) {
    const size_t size = (i % 100 == 0 ? 100000 + i : (i % 10 == 0 ? 2000 + i : 8 + i % 256));
    delete_free_blocks[id][i] = mi_heap_malloc(delete_free_heap, size);
  }
  for (size_t i = 0; i < DELETE_FREE_BLOCKS; i += 3) {
    mi_free(delete_free_blocks[id][i]);
    delete_free_blocks[id][i] = NULL;
  }
  mi_thread_heap_release(delete_free_heap);
}

static void delete_free_worker(size_t id) {
  for (size_t i = 0; i < DELETE_FREE_BLOCKS; i++) {
    mi_free(delete_free_blocks[id][i]);
  }
}

static bool test_heap_delete_concurrent_free(void) {
  const long disallow_arena_alloc = mi_option_get(mi_option_disallow_arena_alloc);
  for (int iter = 0; iter < MI_TEST_ITERS(20); iter++) {
    mi_option_set(mi_option_disallow_arena_alloc, iter % 2);  // odd iterations use OS allocated pages
    delete_free_heap = mi_heap_new();
    if (delete_free_heap == NULL) return false;
    test_thread_t threads[DELETE_FREE_THREADS];
    test_worker_t workers[DELETE_FREE_THREADS];
    for (size_t i = 0; i < DELETE_FREE_THREADS; i++) {
      workers[i].fun = &delete_free_alloc_worker; workers[i].id = i;
      if (!test_thread_start(&threads[i], &workers[i])) return false;
    }
    for (size_t i = 0; i < DELETE_FREE_THREADS; i++) { test_thread_join(threads[i]); }
    for (size_t i = 0; i < DELETE_FREE_THREADS; i++) {
      workers[i].fun = &delete_free_worker;
      if (!test_thread_start(&threads[i], &workers[i])) return false;
    }
    mi_heap_delete(delete_free_heap);
    for (size_t i = 0; i < DELETE_FREE_THREADS; i++) { test_thread_join(threads[i]); }
  }
  mi_option_set(mi_option_disallow_arena_alloc, disallow_arena_alloc);
  return true;
}
