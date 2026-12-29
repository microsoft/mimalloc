/* ----------------------------------------------------------------------------
Copyright (c) 2026-2026, Microsoft Research, Daniel Schwartz-Narbonne, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

// Tests for the mimalloc heap profiler (src/profile.c).

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>

#include "mimalloc.h"
#include "mimalloc-profile.h"
#include "mimalloc/decl.h"
#include "mimalloc/types.h"    // MI_PROFILERS_MAX
#include "testhelper.h"

// ---------------------------------------------------------------------------
// Shared callback state (not thread safe!)
// ---------------------------------------------------------------------------

typedef struct {
  mi_profiler_t profiler;
  uint64_t  alloc_count;
  uint64_t  free_count;
  size_t    last_size;
  uint64_t  last_upscaled;
  void*     last_ptr;
} my_profiler_t;

static inline my_profiler_t* downcast( mi_profiler_t* prof ) {
  return (my_profiler_t*)prof;
}

// We store ptr in user_data so on_free can verify the round-trip.

#define TEST_THRESHOLD (16 * 1024)
#define TEST_NONHUGE_SIZE (MI_LARGE_MAX_OBJ_SIZE/2)  // not huge (also on 32-bit) but at least TEST_THRESHOLD so always sampled

static mi_heap_t* observed_heap;
static uint64_t observed_heap_allocs;

static size_t mi_cdecl on_alloc(mi_profiler_t* profiler, mi_profiler_sample_data_t* data, void* ptr, size_t requested_size, size_t threshold, uint64_t bytes_since_last_sample, mi_heap_t* heap) {
  MI_UNUSED(threshold); MI_UNUSED(requested_size);
  if (heap == observed_heap) { observed_heap_allocs++; }
  my_profiler_t* prof = downcast(profiler);
  assert(bytes_since_last_sample >= requested_size);
  prof->alloc_count++;
  prof->last_ptr      = ptr;
  prof->last_size     = requested_size;
  prof->last_upscaled = bytes_since_last_sample;
  // store ptr to verify round-trip
  assert(data->user_data_size >= sizeof(void*));
  assert(data->user_data_size >= prof->profiler.sample_data_size);
  data->user_data[0] = ptr;
  return TEST_THRESHOLD;
}

static void mi_cdecl on_free(mi_profiler_t* profiler, mi_profiler_sample_data_t* data, void* ptr, mi_heap_t* heap) {
  MI_UNUSED(heap); MI_UNUSED_RELEASE(data); MI_UNUSED_RELEASE(ptr);
  my_profiler_t* prof = downcast(profiler);
  prof->free_count++;
  // verify the user_data round-trip
  assert(data->user_data[0] == ptr);
}

static my_profiler_t my_profiler = {
  { // profiler_t
    MI_PROFILE_VERSION,
    "test",          // name
    NULL,            // reserved
    sizeof(void*),   // needed sample data size
    0,               // initial sample rate (default)
    true,            // fixed sample rate (deterministic)
    &on_alloc,
    &on_free,
    NULL,            // reserved1
    NULL,            // on_snapshot
    NULL, NULL,      // reserved
  },
  0, 0, 0, 0, NULL
};




// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// Force at least one sample by allocating well over the threshold.
// (with MI_SAMPLE==1 allocations are counted in batches of up to a page, e.g. 219 KiB in secure mode on 32-bit)
static void allocate_past_threshold(void) {
  size_t total = 0;
  while (total < TEST_THRESHOLD * 128) {
    void* p = mi_malloc(4096);
    mi_free(p);
    total += 4096;
    // mi_collect()
  }
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

#if MI_GUARDED >= 2
static void test_profiler_restart_with_guarded_sampling(void) {
  CHECK_BODY("profiler: restart accounts for the shared guarded countdown") {
    mi_theap_t* theap = mi_theap_get_default();
    mi_theap_guarded_set_sample_rate(theap, 1024, 1);
    mi_theap_guarded_set_size_bound(theap, 0, SIZE_MAX);
    void* sampled = mi_malloc(1024 * 1024);
    // Let a guarded sample restart the shared countdown before restarting profiling.
    void* guarded = mi_malloc(64);
    mi_profiler_stop(&my_profiler.profiler);
    mi_profiler_start(&my_profiler.profiler);
    const uint64_t before = my_profiler.alloc_count;
    void* p = mi_malloc(4096);
    result = (sampled != NULL && guarded != NULL && p != NULL &&
              my_profiler.alloc_count == before + 1 &&
              my_profiler.last_size == 4096 && my_profiler.last_upscaled >= 4096);
    mi_free(p);
    mi_free(guarded);
    mi_free(sampled);
    mi_theap_guarded_set_sample_rate(theap, (size_t)mi_option_get(mi_option_guarded_sample_rate),
                                   (size_t)mi_option_get(mi_option_guarded_sample_seed));
    mi_theap_guarded_set_size_bound(theap, (size_t)mi_option_get(mi_option_guarded_min),
                                   (size_t)mi_option_get(mi_option_guarded_max));
  }
}
#endif

bool test_profiler_samples(void) {
  CHECK_BODY("profiler: on_alloc called after threshold") {
    uint64_t before = my_profiler.alloc_count;
    allocate_past_threshold();
    result = (my_profiler.alloc_count > before);
  }
  return true;
}

static void test_profiler_aligned(void) {
  CHECK_BODY("profiler: aligned allocation reports the returned pointer and requested size") {
    const size_t size = 4 * TEST_THRESHOLD;
    const uint64_t allocs = my_profiler.alloc_count;
    const uint64_t frees = my_profiler.free_count;
    void* p = mi_malloc_aligned_at(size, 4096, 1);
    result = (p != NULL && my_profiler.alloc_count == allocs + 1 &&
              my_profiler.last_ptr == p && my_profiler.last_size == size);
    mi_free(p);
    result = result && my_profiler.free_count == frees + 1;
  }
}

#define MAXLOOP 100000

static void test_profiler_overaligned_singleton(void) {
  CHECK_BODY("profiler: over-aligned singleton reports the aligned pointer on allocation and free") {
    const size_t size = 4 * TEST_THRESHOLD;
    const size_t alignment = 2 * MI_PAGE_MAX_OVERALLOC_ALIGN;
    const uint64_t allocs = my_profiler.alloc_count;
    const uint64_t frees = my_profiler.free_count;
    uint8_t* p = (uint8_t*)mi_zalloc_aligned(size, alignment);
    result = (p != NULL && (uintptr_t)p % alignment == 0 && mi_usable_size(p) >= size &&
              p[0] == 0 && p[size-1] == 0 && my_profiler.alloc_count == allocs + 1 &&
              my_profiler.last_ptr == p && my_profiler.last_size == size);
    mi_free(p);
    result = result && my_profiler.free_count == frees + 1;
  }
  CHECK_BODY("profiler: over-aligned payload preserves the header pointer and size") {
    const size_t alignment = 2 * MI_PAGE_MAX_OVERALLOC_ALIGN;
    const size_t offset = alignment/2 + 17;
    const size_t size = offset + 4 * TEST_THRESHOLD;
    const uint64_t allocs = my_profiler.alloc_count;
    const uint64_t frees = my_profiler.free_count;
    void* p = mi_malloc_aligned_at(size, alignment, offset);
    result = (p != NULL && ((uintptr_t)p + offset) % alignment == 0 &&
              my_profiler.alloc_count == allocs + 1 && my_profiler.last_ptr == p && my_profiler.last_size == size);
    mi_free(p);
    result = result && my_profiler.free_count == frees + 1;
  }
  CHECK_BODY("profiler: small over-aligned singleton reports the original request size") {
    const uint64_t before = my_profiler.alloc_count;
    for (int i = 0; i < MAXLOOP && my_profiler.alloc_count == before; i++) {
      void* p = mi_malloc_aligned(24, 2 * MI_PAGE_MAX_OVERALLOC_ALIGN);
      if (p==NULL) break;
      mi_free(p);
    }
    result = (my_profiler.alloc_count > before && my_profiler.last_size == 24);
  }
}

static void test_profiler_aligned_size_class(void) {
  CHECK_BODY("profiler: a promoted aligned size class preserves the requested size") {
    const uint64_t before = my_profiler.alloc_count;
    for (int i = 0; i < MAXLOOP && my_profiler.alloc_count == before; i++) {
      void* p = mi_malloc_aligned(24, 64);
      if (p==NULL) break;
      mi_free(p);
    }
    result = (my_profiler.alloc_count > before && my_profiler.last_size == 24);
  }
}

bool test_profiler_record_fields(void) {
  CHECK_BODY("profiler: record ptr and size are non-zero") {
    uint64_t before = my_profiler.alloc_count;
    int count;
    for (count = 0; my_profiler.alloc_count == before && count < MAXLOOP; count++) {
      void* p = mi_malloc(1024);
      mi_free(p);
    }
    assert(count!=MAXLOOP);
    result = (my_profiler.last_ptr != NULL && my_profiler.last_size > 0 && my_profiler.last_upscaled > 0 && count!=MAXLOOP);
  }
  return true;
}

bool test_profiler_on_free_called(void) {
  CHECK_BODY("profiler: on_free called for sampled allocation") {
    uint64_t alloc_before = my_profiler.alloc_count;
    uint64_t free_before  = my_profiler.free_count;

    // Keep the pointer live until we confirm a sample was taken, then free it.
    void* sampled = NULL;
    int count;
    for (count = 0; my_profiler.alloc_count == alloc_before && count < MAXLOOP; count++) {
      if (sampled) { mi_free(sampled); }
      sampled = mi_malloc(1024);
    }
    // At this point my_profiler.last_ptr is the sampled pointer.
    // Free it and check on_free fires.
    void* expected = my_profiler.last_ptr;
    mi_free(expected);
    sampled = NULL;
    assert(count!=MAXLOOP);
    result = (my_profiler.free_count > free_before && count!=MAXLOOP);
  }
  return true;
}

bool test_profiler_upscaled_at_least_size(void) {
  CHECK_BODY("profiler: upscaled_size >= size") {
    uint64_t before = my_profiler.alloc_count;
    int count;
    for (count = 0; my_profiler.alloc_count == before && count < MAXLOOP; count++) {
      void* p = mi_malloc(256);
      mi_free(p);
    }
    assert(count!=MAXLOOP);
    result = (my_profiler.last_upscaled >= my_profiler.last_size && count!=MAXLOOP);
  }
  return true;
}

bool test_profiler_free_count_le_alloc_count(void) {
  CHECK_BODY("profiler: on_free never called more times than on_alloc") {
    // Free can only fire for sampled allocations, so free_count <= alloc_count
    // must hold at all times.
    allocate_past_threshold();
    result = (my_profiler.free_count <= my_profiler.alloc_count);
  }
  return true;
}

// A sampled block is reallocated with `alignment` (or none if 0) to `newsize`; check it is sampled as a free and an allocation.
static bool realloc_is_resampled(void** p, size_t newsize, size_t alignment) {
  const uint64_t allocs = my_profiler.alloc_count;
  const uint64_t frees  = my_profiler.free_count;
  void* const q = (alignment==0 ? mi_realloc(*p, newsize) : mi_realloc_aligned(*p, newsize, alignment));
  if (q == NULL) return false;
  *p = q;
  return (my_profiler.alloc_count == allocs + 1 && my_profiler.free_count == frees + 1 &&
          my_profiler.last_ptr == q && my_profiler.last_size == newsize && mi_usable_size(q) >= newsize);
}

static void test_profiler_realloc(void) {
  CHECK_BODY("profiler: a reallocation is sampled as a free and an allocation (also in place)") {
    const size_t size = 4 * 1024 * 1024;  // always sampled with the fixed sample rate
    for (size_t alignment = 0; alignment <= 4096 && result; alignment += 4096) {
      const uint64_t allocs = my_profiler.alloc_count;
      uint8_t* p = (uint8_t*)(alignment==0 ? mi_malloc(size) : mi_malloc_aligned(size, alignment));
      result = (p != NULL && my_profiler.alloc_count == allocs + 1);
      if (!result) break;
      p[0] = 1; p[size-1] = 2;
      result = realloc_is_resampled((void**)&p, 2*size, alignment) && p[0] == 1 && p[size-1] == 2;  // grow (in place if possible)
      uint8_t* const q = p;
      result = result && realloc_is_resampled((void**)&p, 2*size - 4096, alignment) && p == q && p[0] == 1;  // shrink in place
      const uint64_t frees = my_profiler.free_count;
      mi_free(p);
      result = result && my_profiler.free_count == frees + 1;
    }
  }
  CHECK_BODY("profiler: a (non-huge) profiled block is reallocated afresh") {
    void* p = mi_malloc(TEST_NONHUGE_SIZE);
    void* const q = p;
    result = realloc_is_resampled(&p, TEST_NONHUGE_SIZE - 1024, 0) && p != q;
    mi_free(p);
  }
  CHECK_BODY("profiler: an unprofiled block that shrinks in place is not sampled") {
    void* p = NULL;
    for (int i = 0; i < MAXLOOP && p == NULL; i++) {
      const uint64_t allocs = my_profiler.alloc_count;
      p = mi_malloc(8192);
      if (my_profiler.alloc_count != allocs) { mi_free(p); p = NULL; }  // sampled
    }
    result = (p != NULL);
    const uint64_t allocs = my_profiler.alloc_count;
    for (int i = 0; i < MAXLOOP && result; i++) {
      result = (mi_realloc(p, 8000 + (i%2)) == p);
    }
    result = result && my_profiler.alloc_count == allocs;
    mi_free(p);
  }
  CHECK_BODY("profiler: mi_expand fails for a (non-huge) profiled block") {
    void* p = mi_malloc(TEST_NONHUGE_SIZE);
    const uint64_t allocs = my_profiler.alloc_count;
    const uint64_t frees  = my_profiler.free_count;
    result = (mi_expand(p, TEST_NONHUGE_SIZE - 1024) == NULL && my_profiler.alloc_count == allocs && my_profiler.free_count == frees);
    mi_free(p);
  }
  CHECK_BODY("profiler: mi_expand of a huge profiled block is sampled as a reallocation in place") {
    const size_t size = 4 * 1024 * 1024;
    void* p = mi_malloc(size);
    const uint64_t allocs = my_profiler.alloc_count;
    const uint64_t frees  = my_profiler.free_count;
    void* const q = mi_expand(p, size - 4096);
    result = (q == p && my_profiler.alloc_count == allocs + 1 && my_profiler.free_count == frees + 1 &&
              my_profiler.last_ptr == q && my_profiler.last_size == size - 4096);
    mi_free(p);
  }
}

static my_profiler_t my_profiler2 = {
  { MI_PROFILE_VERSION, "test2", NULL, sizeof(void*), 0, true, &on_alloc, &on_free, NULL, NULL, NULL, NULL },
  0, 0, 0, 0, NULL
};

// allocate until `prof` samples an allocation and return it (still live)
static void* allocate_sampled(my_profiler_t* prof) {
  const uint64_t before = prof->alloc_count;
  void* p = NULL;
  for (int count = 0; prof->alloc_count == before && count < MAXLOOP; count++) {
    mi_free(p);
    p = mi_malloc(1024);
  }
  return (prof->alloc_count == before ? NULL : p);
}

bool test_profiler_switch(void) {
  CHECK_BODY("profiler: on_free not called for allocations sampled before a re-attach or by another profiler") {
    void* p0 = allocate_sampled(&my_profiler);
    void* p1 = allocate_sampled(&my_profiler);
    void* p2 = allocate_sampled(&my_profiler);
    // pausing keeps passing earlier allocations to on_free
    mi_profiler_stop(&my_profiler.profiler);
    mi_profiler_start(&my_profiler.profiler);
    uint64_t free_before = my_profiler.free_count;
    mi_free(p0);
    const bool pause_ok = (p0 != NULL && my_profiler.free_count == free_before + 1);
    // re-attach: allocations sampled before are no longer passed to on_free
    mi_profile(NULL);
    mi_profile(&my_profiler.profiler);
    mi_profiler_start(&my_profiler.profiler);
    free_before = my_profiler.free_count;
    mi_free(p1);
    const bool restart_ok = (p1 != NULL && my_profiler.free_count == free_before);
    // switch to another profiler: allocations sampled by the previous profiler are not passed to on_free
    mi_profiler_stop(&my_profiler.profiler);
    mi_profile(NULL);
    mi_profile(&my_profiler2.profiler);
    mi_profiler_start(&my_profiler2.profiler);
    mi_free(p2);
    const bool switch_ok = (p2 != NULL && my_profiler2.free_count == 0 && my_profiler.free_count == free_before);
    // but allocations sampled by the new profiler are
    void* p3 = allocate_sampled(&my_profiler2);
    mi_free(p3);
    const bool new_ok = (p3 != NULL && my_profiler2.free_count == 1);
    mi_profiler_stop(&my_profiler2.profiler);
    mi_profile(NULL);
    result = (pause_ok && restart_ok && switch_ok && new_ok);
  }
  return true;
}


// the usable size returned by `mi_umalloc` must not exceed the usable size of a sampled (interior) block
static void test_profiler_umalloc_usable_size(void) {
  CHECK_BODY("profiler: mi_umalloc usable size of a sampled block") {
    mi_profile(&my_profiler.profiler);
    mi_profiler_start(&my_profiler.profiler);
    const uint64_t before = my_profiler.alloc_count;
    void* p = NULL;
    size_t usable = 0;
    for (int count = 0; my_profiler.alloc_count == before && count < MAXLOOP; count++) {
      mi_free(p);
      p = mi_umalloc(1024, &usable);
    }
    result = (my_profiler.alloc_count != before && p != NULL && my_profiler.last_ptr == p &&
              usable >= 1024 && usable == mi_usable_size(p));
    mi_free(p);
    mi_profiler_stop(&my_profiler.profiler);
    mi_profile(NULL);
  }
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

static bool allocate_from_heap(mi_heap_t* heap) {
  for (size_t i = 0; i < 4096; i++) {
    void* p = mi_heap_malloc(heap, 1024 * 1024);
    if (p == NULL) return false;
    mi_free(p);
  }
  return true;
}

static void test_profiler_disabled_heap(void) {
  CHECK_BODY("profiler: disabled heap stays excluded after detach and reattach") {
    mi_heap_t* disabled = mi_heap_new();
    mi_heap_t* enabled = mi_heap_new();
    result = (disabled != NULL && enabled != NULL);
    if (result) {
      mi_heap_profile_disable(disabled);
      for (size_t i = 0; result && i < 2; i++) {
        result = mi_profile(&my_profiler.profiler);
        mi_profiler_start(&my_profiler.profiler);
        observed_heap = disabled;
        uint64_t before = observed_heap_allocs;
        result = allocate_from_heap(disabled) && observed_heap_allocs == before && result;
        observed_heap = enabled;
        before = observed_heap_allocs;
        result = allocate_from_heap(enabled) && observed_heap_allocs > before && result;
        mi_profiler_stop(&my_profiler.profiler);
        result = mi_profile(NULL) && result;
      }
    }
    if (disabled != NULL) { mi_heap_delete(disabled); }
    if (enabled != NULL) { mi_heap_delete(enabled); }
    observed_heap = NULL;
  }
}

static my_profiler_t my_profilers[MI_PROFILERS_MAX];

static void test_profiler_multiple(void) {
  #if MI_PROFILERS_MAX > 1
  CHECK_BODY("profiler: multiple profilers co-sample and can be detached separately") {
    mi_profile(NULL);
    my_profiler2.alloc_count = my_profiler2.free_count = 0;
    result = mi_profile(&my_profiler.profiler) && mi_profile(&my_profiler2.profiler) && !mi_profile(&my_profiler.profiler);
    // both start at a sample rate of 1 on the main theap and then use the same fixed rate, so they always co-sample
    mi_profiler_start(&my_profiler.profiler);
    mi_profiler_start(&my_profiler2.profiler);
    const uint64_t alloc_before = my_profiler.alloc_count;
    const uint64_t free_before = my_profiler.free_count;
    void* p = allocate_sampled(&my_profiler2);
    result = result && p != NULL && my_profiler.alloc_count == alloc_before + 1 && my_profiler.last_ptr == p && my_profiler2.last_ptr == p;
    mi_free(p);
    result = result && my_profiler.free_count == free_before + 1 && my_profiler2.free_count == 1;
    // after detaching the first profiler, only the second one keeps sampling
    result = mi_profile_detach(&my_profiler.profiler) && !mi_profile_detach(&my_profiler.profiler) && result;
    const uint64_t alloc_count = my_profiler.alloc_count;
    p = allocate_sampled(&my_profiler2);
    result = result && p != NULL && my_profiler.alloc_count == alloc_count;
    mi_free(p);
    result = result && my_profiler2.free_count == 2;
    mi_profiler_stop(&my_profiler.profiler);
    mi_profiler_stop(&my_profiler2.profiler);
    mi_profile(NULL);
  }
  #endif
  CHECK_BODY("profiler: at most MI_PROFILERS_MAX profilers can be attached") {
    for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
      my_profilers[i] = my_profiler2;
      result = mi_profile(&my_profilers[i].profiler) && result;
    }
    result = !mi_profile(&my_profiler.profiler) && result;
    result = mi_profile_detach(&my_profilers[0].profiler) && mi_profile(&my_profiler.profiler) && result;
    mi_profile(NULL);
  }
}

static void test_profiler_version(void) {
  CHECK_BODY("profiler: a profiler with another version is not attached") {
    static my_profiler_t old_profiler = { { 0 /* version */, NULL, NULL, sizeof(void*), 0, true, &on_alloc, &on_free, NULL, NULL, NULL, NULL }, 0, 0, 0, 0, NULL };
    result = !mi_profile(&old_profiler.profiler) && mi_profile(&my_profiler.profiler);
    mi_profile(NULL);
  }
}

// ---------------------------------------------------------------------------
// A profiler that allocates in its own heap (as the builtin pprof profiler does), issue #1545
// ---------------------------------------------------------------------------

static mi_arena_id_t reentry_arena;
static mi_heap_t* reentry_heap;
static size_t reentry_samples;

static size_t mi_cdecl on_alloc_reentry(mi_profiler_t* profiler, mi_profiler_sample_data_t* data, void* ptr, size_t requested_size, size_t threshold, uint64_t bytes_since_last_sample, mi_heap_t* heap) {
  MI_UNUSED(profiler); MI_UNUSED(data); MI_UNUSED(ptr); MI_UNUSED(requested_size); MI_UNUSED(bytes_since_last_sample); MI_UNUSED(heap);
  reentry_samples++;
  if (reentry_heap != NULL) { mi_free(mi_heap_malloc(reentry_heap, 64)); }
  return threshold;
}

static void mi_cdecl on_snapshot_reentry(mi_profiler_t* profiler) {
  MI_UNUSED(profiler);
  mi_free(mi_heap_malloc(reentry_heap, 4096));
}

static mi_profiler_t reentry_profiler = { MI_PROFILE_VERSION, "reentry", NULL, 0, 1, true, &on_alloc_reentry, NULL, NULL, &on_snapshot_reentry, NULL, NULL };

static mi_heap_t* reentry_heap_new(void) {
  reentry_heap = NULL;
  mi_heap_t* const heap = mi_heap_new_in_arena(reentry_arena);
  if (heap != NULL) { mi_heap_profile_disable(heap); }
  return heap;
}

static bool reentry_worker(void) {
  // take the generic path until this thread picks up the started profiler (and then samples every allocation)
  // (the main thread may already have sampled, e.g. the thread-local storage that `pthread_create` allocates)
  const size_t initial_samples = reentry_samples;
  for (size_t i = 0; i < 10000 && reentry_samples == initial_samples; i++) {
    mi_free(mi_malloc(1024 * 1024));
  }
  if (reentry_samples == initial_samples) return false;
  // the snapshot allocates the arena pages for the fresh heap but is itself not sampled
  reentry_heap = reentry_heap_new();
  if (reentry_heap == NULL) return false;
  size_t samples = reentry_samples;
  mi_profiler_snapshot(&reentry_profiler);
  bool result = (reentry_samples == samples);
  mi_heap_delete(reentry_heap);
  // the first allocation in a fresh heap allocates its arena pages, which is sampled and re-enters through `on_alloc`
  // (except in secure mode where the arena pages are allocated as meta data)
  reentry_heap = reentry_heap_new();
  if (reentry_heap == NULL) return false;
  samples = reentry_samples;
  void* const p = mi_heap_malloc(reentry_heap, 64);
  result = result && p != NULL;
  #if !MI_SECURE
  result = result && reentry_samples > samples;
  #endif
  mi_free(p);
  mi_heap_delete(reentry_heap);
  reentry_heap = NULL;
  return result;  // a page that was lost during the re-entry would hang on thread exit
}

static void test_profiler_reentry(void) {
  CHECK_THREADS_BODY("profiler: on_alloc and on_snapshot can allocate in a fresh heap of the profiler") {
    mi_profile(NULL);
    result = (mi_reserve_os_memory_ex(64 * 1024 * 1024, false, false, true, &reentry_arena) == 0) && mi_profile(&reentry_profiler);
    mi_profiler_start(&reentry_profiler);
    result = result && mi_run_on_thread(&reentry_worker);
    mi_profiler_stop(&reentry_profiler);
    mi_profile(NULL);
  }
}

// ---------------------------------------------------------------------------
// Page accounting with `on_page`
// ---------------------------------------------------------------------------

typedef struct page_profiler_s {
  mi_profiler_t profiler;
  bool   accept;            // accept acquisitions
  bool   accept_reserve;    // accept reservations
  size_t reserve_calls;
  size_t acquire_calls;
  size_t release_calls;
  size_t acquired_bytes;
  size_t released_bytes;
  size_t errors;            // releases beyond the acquired bytes, or an unexpected `page` argument
} page_profiler_t;

static bool mi_cdecl on_page(mi_profiler_t* profiler, mi_on_page_event_t event, size_t page_full_size, size_t block_size, const mi_page_t* page, mi_heap_t* heap) {
  MI_UNUSED(heap); MI_UNUSED(block_size);
  page_profiler_t* const pp = (page_profiler_t*)profiler;
  if (page_full_size == 0 || (page == NULL) != (event == MI_ON_PAGE_RESERVE)) { pp->errors++; }
  if (event == MI_ON_PAGE_RESERVE) {
    pp->reserve_calls++;
    return pp->accept_reserve;
  }
  if (event == MI_ON_PAGE_ACQUIRE) {
    pp->acquire_calls++;
    if (!pp->accept) return false;
    pp->acquired_bytes += page_full_size;
  }
  else {
    pp->release_calls++;
    pp->released_bytes += page_full_size;
    if (pp->released_bytes > pp->acquired_bytes) { pp->errors++; }
  }
  return true;
}

static void page_profiler_init(page_profiler_t* pp, bool accept) {
  static const mi_profiler_t page_only = { MI_PROFILE_VERSION, "page", NULL, 0, 0, false, NULL, NULL, NULL, NULL, &on_page, NULL };
  memset(pp, 0, sizeof(*pp));
  pp->profiler = page_only;
  pp->accept = accept;
  pp->accept_reserve = true;
}

static bool page_profiler_balanced(const page_profiler_t* pp) {
  return (pp->errors == 0 && pp->acquired_bytes == pp->released_bytes);
}

// A new heap with the page profiler attached.
static mi_heap_t* page_heap_new(page_profiler_t* pp) {
  mi_heap_t* const heap = mi_heap_new();
  if (heap == NULL) return NULL;
  if (!mi_heap_profile(heap, &pp->profiler)) {
    mi_heap_destroy(heap);
    return NULL;
  }
  return heap;
}

static void* page_heap_alloc(mi_heap_t* heap, size_t size, size_t alignment, bool zero) {
  return (alignment != 0 ? mi_heap_malloc_aligned(heap, size, alignment) : (zero ? mi_heap_zalloc(heap, size) : mi_heap_malloc(heap, size)));
}

// A vetoed reservation or acquisition fails the allocation like out-of-memory; after accepting, the page is
// acquired and released on destroy.
static bool test_page_veto_ex(size_t size, size_t alignment, bool zero, bool veto_reserve) {
  page_profiler_t pp;
  page_profiler_init(&pp, veto_reserve);
  pp.accept_reserve = !veto_reserve;
  mi_heap_t* const heap = page_heap_new(&pp);
  if (heap == NULL) return false;
  errno = 0;
  void* p = page_heap_alloc(heap, size, alignment, zero);
  bool result = (p == NULL && errno == ENOMEM && pp.reserve_calls >= 1 && pp.acquired_bytes == 0 && pp.release_calls == 0);
  result = result && (veto_reserve ? pp.acquire_calls == 0 : pp.acquire_calls >= 1);
  pp.accept = pp.accept_reserve = true;
  p = page_heap_alloc(heap, size, alignment, zero);
  result = result && p != NULL && pp.acquired_bytes > 0 && pp.release_calls == 0;
  if (p != NULL && alignment != 0) { result = result && ((uintptr_t)p % alignment == 0); }
  if (p != NULL && zero) {
    for (size_t i = 0; i < size; i++) { result = result && ((uint8_t*)p)[i] == 0; }
  }
  mi_free(p);
  mi_heap_destroy(heap);
  return (result && pp.release_calls >= 1 && page_profiler_balanced(&pp));
}

static bool test_page_veto(size_t size, size_t alignment, bool zero) {
  return (test_page_veto_ex(size, alignment, zero, true) && test_page_veto_ex(size, alignment, zero, false));
}

// Pages are also charged when arena allocation is disallowed (and pages come from the OS).
static bool test_page_disallow_arena_alloc(bool delete_heap) {
  const long disallow_arena_alloc = mi_option_get(mi_option_disallow_arena_alloc);
  mi_option_enable(mi_option_disallow_arena_alloc);
  page_profiler_t pp;
  page_profiler_init(&pp, true);
  mi_heap_t* const heap = page_heap_new(&pp);
  bool result = (heap != NULL);
  if (result) {
    void* small = mi_heap_malloc(heap, 37);
    void* large = mi_heap_malloc(heap, 8 * 1024 * 1024);
    result = (small != NULL && large != NULL && pp.acquire_calls >= 2 && pp.release_calls == 0);
    if (delete_heap) { mi_heap_delete(heap); } else { mi_heap_destroy(heap); }
    result = result && page_profiler_balanced(&pp);
    if (delete_heap) {
      // the pages moved to the main heap and are no longer reported to this profiler
      const size_t release_calls = pp.release_calls;
      mi_free(small);
      mi_free(large);
      mi_collect(true);
      result = result && pp.release_calls == release_calls;
    }
  }
  mi_option_set(mi_option_disallow_arena_alloc, disallow_arena_alloc);
  return (result && page_profiler_balanced(&pp));
}

// A page that is freed before the heap is destroyed is released once.
static bool test_page_release_before_destroy(void) {
  page_profiler_t pp;
  page_profiler_init(&pp, true);
  mi_heap_t* const heap = page_heap_new(&pp);
  if (heap == NULL) return false;
  void* p = mi_heap_malloc(heap, 8 * 1024 * 1024);
  mi_free(p);
  mi_heap_collect(heap, true);
  bool result = (p != NULL && pp.release_calls == 1 && page_profiler_balanced(&pp));
  mi_heap_destroy(heap);
  return (result && pp.release_calls == 1 && page_profiler_balanced(&pp));
}

// A reserved block is acquired with its committed size, and growing in place re-acquires it with the new size.
static bool test_page_reserve_grow(void) {
  page_profiler_t pp;
  page_profiler_init(&pp, true);
  mi_heap_t* const heap = page_heap_new(&pp);
  if (heap == NULL) return false;
  const size_t reserve = (sizeof(void*) >= 8 ? 1024 * 1024 * 1024 : 64 * 1024 * 1024);
  void* p = mi_heap_malloc_reserve(heap, 1024 * 1024, reserve);
  bool result = (p != NULL && pp.acquired_bytes - pp.released_bytes < reserve);
  void* q = mi_heap_realloc(heap, p, 8 * 1024 * 1024);
  const size_t current = pp.acquired_bytes - pp.released_bytes;
  result = result && q != NULL && current >= 8 * 1024 * 1024 && current < reserve;
  mi_free(q);
  mi_heap_collect(heap, true);
  result = result && page_profiler_balanced(&pp);
  mi_heap_destroy(heap);
  return (result && page_profiler_balanced(&pp));
}

// A deleted heap releases its pages while the blocks stay valid in the main heap.
static bool test_page_delete_releases(void) {
  page_profiler_t pp;
  page_profiler_init(&pp, true);
  mi_heap_t* const heap = page_heap_new(&pp);
  if (heap == NULL) return false;
  uint8_t* const p = (uint8_t*)mi_heap_malloc(heap, 64);
  if (p == NULL) { mi_heap_destroy(heap); return false; }
  *p = 42;
  mi_heap_delete(heap);
  bool result = (pp.release_calls == 1 && page_profiler_balanced(&pp) && *p == 42);
  mi_free(p);
  mi_collect(true);
  return (result && pp.release_calls == 1 && page_profiler_balanced(&pp));
}

typedef struct page_move_target_s {
  page_profiler_t   pp;
  const page_profiler_t* source;
  size_t            block_size;
  bool              acquired_before_release;
} page_move_target_t;

static bool mi_cdecl on_page_move_target(mi_profiler_t* profiler, mi_on_page_event_t event, size_t page_full_size, size_t block_size, const mi_page_t* page, mi_heap_t* heap) {
  page_move_target_t* const target = (page_move_target_t*)profiler;
  if (block_size != target->block_size) return true;  // the main heap also has pages that predate this profiler
  if (event == MI_ON_PAGE_ACQUIRE) { target->acquired_before_release = (heap == mi_heap_main() && target->source->release_calls == 0); }
  return on_page(profiler, event, page_full_size, block_size, page, heap);
}

// A page that moves to a profiled heap is acquired by the destination before it is released by the source.
static bool test_page_move_to_profiled_heap(void) {
  page_profiler_t source;
  page_profiler_init(&source, true);
  mi_heap_t* const heap = page_heap_new(&source);
  if (heap == NULL) return false;
  uint8_t* const p = (uint8_t*)mi_heap_malloc(heap, 8 * 1024 * 1024);
  if (p == NULL) { mi_heap_destroy(heap); return false; }
  page_move_target_t target;
  page_profiler_init(&target.pp, true);
  target.pp.profiler.on_page = &on_page_move_target;
  target.source = &source;
  target.block_size = mi_allocated_size(p);
  target.acquired_before_release = false;
  if (!mi_heap_profile(mi_heap_main(), &target.pp.profiler)) { mi_heap_destroy(heap); return false; }
  *p = 42;
  mi_heap_delete(heap);
  const bool moved = (mi_heap_contains(mi_heap_main(), p) && *p == 42);
  mi_free(p);
  mi_collect(true);
  const bool detached = mi_heap_profile_detach(mi_heap_main(), &target.pp.profiler);
  return (moved && detached && target.acquired_before_release &&
          source.release_calls == 1 && page_profiler_balanced(&source) &&
          target.pp.acquire_calls == 1 && target.pp.release_calls == 1 && page_profiler_balanced(&target.pp) &&
          target.pp.released_bytes == source.released_bytes);
}

// An abandoned page is reclaimed by another thread without acquiring it again.
static mi_heap_t* page_reclaim_heap;

static bool page_abandon_worker(void) {
  mi_theap_guarded_set_sample_rate(mi_heap_theap(page_reclaim_heap), 0, 0);
  return (mi_heap_malloc(page_reclaim_heap, 37) != NULL);  // leave the block so the page is abandoned on thread exit
}

static bool page_reclaim_worker(void) {
  mi_theap_guarded_set_sample_rate(mi_heap_theap(page_reclaim_heap), 0, 0);
  void* const p = mi_heap_malloc(page_reclaim_heap, 37);
  mi_free(p);
  return (p != NULL);
}

static bool test_page_reclaim(void) {
  page_profiler_t pp;
  page_profiler_init(&pp, true);
  page_reclaim_heap = page_heap_new(&pp);
  if (page_reclaim_heap == NULL) return false;
  bool result = mi_run_on_thread(&page_abandon_worker) && pp.acquire_calls == 1;
  pp.accept = false;  // the reclaimed page needs no new acquisition
  result = result && mi_run_on_thread(&page_reclaim_worker) && pp.acquire_calls == 1 && pp.release_calls == 0;
  mi_heap_destroy(page_reclaim_heap);
  page_reclaim_heap = NULL;
  return (result && pp.release_calls == 1 && page_profiler_balanced(&pp));
}

// With two page profilers, a veto by either one fails the allocation and the other is released again.
static bool test_page_multiple_profilers(void) {
  #if MI_PROFILERS_MAX > 1
  page_profiler_t first;
  page_profiler_t second;
  page_profiler_init(&first, true);
  page_profiler_init(&second, false);
  mi_heap_t* const heap = page_heap_new(&first);
  if (heap == NULL) return false;
  if (!mi_heap_profile(heap, &second.profiler)) { mi_heap_destroy(heap); return false; }
  errno = 0;
  void* p = mi_heap_malloc(heap, 37);
  bool result = (p == NULL && errno == ENOMEM && second.acquire_calls >= 1 && second.acquired_bytes == 0);
  result = result && first.acquire_calls == second.acquire_calls && first.release_calls == first.acquire_calls && page_profiler_balanced(&first);
  second.accept = true;
  p = mi_heap_malloc(heap, 37);
  result = result && p != NULL && second.acquired_bytes > 0 && first.acquired_bytes - first.released_bytes == second.acquired_bytes;
  mi_free(p);
  mi_heap_destroy(heap);
  return (result && page_profiler_balanced(&first) && page_profiler_balanced(&second));
  #else
  return true;
  #endif
}

// A started profiler with only `on_page` does not cause any sampling.
static bool test_page_only_no_sampling(void) {
  page_profiler_t pp;
  page_profiler_init(&pp, true);
  mi_heap_t* const heap = page_heap_new(&pp);
  if (heap == NULL) return false;
  mi_profiler_start(&pp.profiler);
  bool result = true;
  for (size_t i = 0; result && i < 1000; i++) {
    void* const p = mi_heap_malloc(heap, 64 * 1024);
    result = (p != NULL);
    mi_free(p);
  }
  // check only the sampling state of our slot, as other profilers may be inherited from the subprocess
  mi_theap_t* const theap = mi_heap_theap(heap);
  bool found = false;
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    if (heap->profilers[i] == &pp.profiler) { found = true; result = result && theap->profilers[i].sample_rate == 0; }
  }
  result = result && found;
  mi_profiler_stop(&pp.profiler);
  mi_heap_destroy(heap);
  return (result && page_profiler_balanced(&pp));
}

static void test_page_profiler(void) {
  CHECK("page profiler: veto tiny", test_page_veto(1, 0, false));
  CHECK("page profiler: veto small", test_page_veto(37, 0, false));
  CHECK("page profiler: veto 8KiB", test_page_veto(8192, 0, false));
  CHECK("page profiler: veto 64KiB", test_page_veto(65536, 0, false));
  CHECK("page profiler: veto 1MiB", test_page_veto(1024 * 1024, 0, false));
  CHECK("page profiler: veto 8MiB", test_page_veto(8 * 1024 * 1024, 0, false));
  CHECK("page profiler: veto aligned", test_page_veto(97, 1024 * 1024, false));
  CHECK("page profiler: veto zero", test_page_veto(128, 0, true));
  CHECK("page profiler: veto OS page", test_page_veto(mi_arena_max_object_size() + 1024 * 1024, 0, false));
  CHECK("page profiler: disallow arena alloc, destroy", test_page_disallow_arena_alloc(false));
  CHECK("page profiler: disallow arena alloc, delete", test_page_disallow_arena_alloc(true));
  CHECK("page profiler: release before destroy", test_page_release_before_destroy());
  CHECK("page profiler: reserve and grow in place", test_page_reserve_grow());
  CHECK("page profiler: delete releases pages", test_page_delete_releases());
  CHECK("page profiler: move to a profiled heap", test_page_move_to_profiled_heap());
  CHECK_THREADS("page profiler: reclaim does not acquire again", test_page_reclaim());
  CHECK("page profiler: veto by one of two profilers", test_page_multiple_profilers());
  CHECK("page profiler: page-only profiler does not sample", test_page_only_no_sampling());
}

int main(void) {
  mi_profile(&my_profiler.profiler);
  mi_profiler_start(&my_profiler.profiler);

  #if MI_GUARDED >= 2
  test_profiler_restart_with_guarded_sampling();
  #endif
  test_profiler_upscaled_at_least_size();
  test_profiler_samples();
  test_profiler_aligned();
  test_profiler_overaligned_singleton();
  test_profiler_aligned_size_class();
  test_profiler_realloc();
  test_profiler_record_fields();
  test_profiler_on_free_called();
  test_profiler_free_count_le_alloc_count();
  test_profiler_switch();
  test_profiler_disabled_heap();
  test_profiler_umalloc_usable_size();
  test_profiler_multiple();
  test_profiler_version();
  test_profiler_reentry();
  test_page_profiler();

  return print_test_summary();
}
