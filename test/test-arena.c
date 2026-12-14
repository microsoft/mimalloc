#include "../src/arena/arena.h"
#include "../src/arena/arena-page.h"
#include "../src/alloc/page.h"
#include "mimalloc/alloc/alloc.h"
#include "mimalloc/alloc/free.h"
#include "mimalloc/alloc/page.h"
#include "mimalloc/heap/theap.h"
#include "mimalloc/prim/prim.h"
#include "mimalloc/prim/prim-tls.h"  // _mi_theap_default
#include "mimalloc/prim/os.h"
#include "mimalloc/util/memid.h"
#include "testhelper.h"

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__) && !defined(__wasi__)
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static mi_subproc_t test_subproc;
static mi_heap_t test_heap;
static mi_arena_t test_arenas[6];

typedef struct arena_visit_s {
  size_t indexes[6];
  size_t count;
  size_t stop_after;
} arena_visit_t;

typedef struct arena_visit_info_s {
  arena_visit_t* visit;
} arena_visit_info_t;

static void arena_setup(size_t count) {
  test_heap.subproc = &test_subproc;
  test_heap.heap_seq = 0;
  mi_atomic_store_relaxed(&test_subproc.heap_count, 1);
  mi_atomic_store_relaxed(&test_subproc.arena_count, count);
  for (size_t i = 0; i < 6; i++) {
    test_arenas[i].arena_idx = i;
    test_arenas[i].parent = NULL;
    test_arenas[i].is_exclusive = false;
    test_arenas[i].memid.is_pinned = false;
    test_arenas[i].numa_node = 0;
    mi_atomic_store_ptr_release(mi_arena_t, &test_subproc.arenas[i], &test_arenas[i]);
  }
}

static bool arena_record(mi_arena_t* arena, const void* arg, void** result) {
  MI_UNUSED(result);
  const arena_visit_info_t* info = (const arena_visit_info_t*)arg;
  arena_visit_t* visit = info->visit;
  if (visit->count >= 6) return false;
  visit->indexes[visit->count++] = arena->arena_idx;
  return (visit->stop_after == 0 || visit->count < visit->stop_after);
}

static bool arena_matches(const arena_visit_t* visit, const size_t* expected, size_t count) {
  if (visit->count != count) return false;
  for (size_t i = 0; i < count; i++) {
    if (visit->indexes[i] != expected[i]) return false;
  }
  return true;
}

static bool test_arena_order(void) {
  for (size_t count = 0; count <= 6; count++) {
    arena_setup(count);
    for (size_t tseq = 0; tseq < 8; tseq++) {
      arena_visit_t visit = { { 0 }, 0, 0 };
      const arena_visit_info_t info = { &visit };
      if (!mi_forall_arenas(&test_heap, NULL, tseq, &arena_record, &info, NULL)) return false;
      if (visit.count != count) return false;
      for (size_t i = 0; i < count; i++) {
        const size_t expected = (i + 1 == count ? i : (tseq + i) % (count - 1));
        if (visit.indexes[i] != expected) return false;
      }
    }
  }
  arena_setup(6);
  test_heap.heap_seq = 1;
  mi_atomic_store_relaxed(&test_subproc.heap_count, 2);
  arena_visit_t visit = { { 0 }, 0, 0 };
  const arena_visit_info_t info = { &visit };
  const size_t expected[] = { 3, 4, 0, 1, 2, 5 };
  if (!mi_forall_arenas(&test_heap, NULL, 1, &arena_record, &info, NULL)) return false;
  return arena_matches(&visit, expected, 6);
}

static bool test_arena_filter(void) {
  arena_setup(6);
  mi_atomic_store_ptr_release(mi_arena_t, &test_subproc.arenas[1], NULL);
  test_arenas[2].memid.is_pinned = true;
  test_arenas[2].numa_node = 1;
  test_arenas[3].is_exclusive = true;
  test_arenas[4].numa_node = -1;
  test_arenas[5].numa_node = 1;

  arena_visit_t visit = { { 0 }, 0, 0 };
  const arena_visit_info_t info = { &visit };
  const size_t all[] = { 0, 2, 3, 4, 5 };
  if (!mi_forall_arenas(&test_heap, NULL, 0, &arena_record, &info, NULL) || !arena_matches(&visit, all, 5)) return false;

  visit.count = 0;
  const size_t local[] = { 0, 4 };
  if (!mi_forall_suitable_arenas(&test_heap, NULL, 0, true, 0, false, &arena_record, &info, NULL) ||
      !arena_matches(&visit, local, 2)) return false;

  visit.count = 0;
  const size_t remote[] = { 2, 5 };
  if (!mi_forall_suitable_arenas(&test_heap, NULL, 0, false, 0, true, &arena_record, &info, NULL) ||
      !arena_matches(&visit, remote, 2)) return false;

  visit.count = 0;
  const size_t any[] = { 0, 2, 4, 5 };
  if (!mi_forall_suitable_arenas(&test_heap, NULL, 0, true, -1, true, &arena_record, &info, NULL) ||
      !arena_matches(&visit, any, 4)) return false;

  visit.count = 0;
  if (!mi_forall_suitable_arenas(&test_heap, NULL, 0, false, -1, true, &arena_record, &info, NULL) || visit.count != 0) return false;

  test_arenas[4].parent = &test_arenas[3];
  test_arenas[5].parent = &test_arenas[3];
  test_arenas[4].is_exclusive = true;
  test_arenas[5].is_exclusive = true;
  const size_t family[] = { 3, 4, 5 };
  if (!mi_forall_suitable_arenas(&test_heap, &test_arenas[3], 0, false, 99, false, &arena_record, &info, NULL) ||
      !arena_matches(&visit, family, 3)) return false;

  visit.count = 0;
  test_arenas[3].memid.is_pinned = true;
  const size_t children[] = { 4, 5 };
  if (!mi_forall_suitable_arenas(&test_heap, &test_arenas[3], 0, true, 99, false, &arena_record, &info, NULL) ||
      !arena_matches(&visit, children, 2)) return false;

  visit.count = 0;
  test_arenas[5].parent = NULL;
  const size_t last[] = { 5 };
  if (!mi_forall_arenas(&test_heap, &test_arenas[5], 0, &arena_record, &info, NULL)) return false;
  return arena_matches(&visit, last, 1);
}

static bool test_arena_stop(void) {
  arena_setup(6);
  for (size_t stop = 1; stop <= 6; stop++) {
    arena_visit_t visit = { { 0 }, 0, stop };
    const arena_visit_info_t info = { &visit };
    if (mi_forall_arenas(&test_heap, NULL, 0, &arena_record, &info, NULL) || visit.count != stop) return false;
  }
  test_arenas[0].is_exclusive = true;
  test_arenas[1].memid.is_pinned = true;
  arena_visit_t visit = { { 0 }, 0, 2 };
  const arena_visit_info_t info = { &visit };
  const size_t expected[] = { 2, 3 };
  if (mi_forall_suitable_arenas(&test_heap, NULL, 0, true, -1, false, &arena_record, &info, NULL)) return false;
  return arena_matches(&visit, expected, 2);
}

static bool arena_publish(mi_arena_t* arena, const void* arg, void** result) {
  mi_atomic_store_relaxed(&test_subproc.arena_count, 6);
  return arena_record(arena, arg, result);
}

static bool test_arena_snapshot(void) {
  arena_setup(3);
  arena_visit_t visit = { { 0 }, 0, 0 };
  const arena_visit_info_t info = { &visit };
  const size_t expected[] = { 0, 1, 2 };
  if (!mi_forall_arenas(&test_heap, NULL, 0, &arena_publish, &info, NULL)) return false;
  return arena_matches(&visit, expected, 3);
}

static bool arena_find(mi_arena_t* arena, const void* arg, void** result) {
  const size_t* index = (const size_t*)arg;
  if (arena->arena_idx != *index) return true; // continue
  if (result != NULL) *result = arena;
  return false; // break
}

static bool test_arena_result(void) {
  arena_setup(6);
  const size_t index = 3;
  void* found = NULL;
  if (mi_forall_arenas(&test_heap, NULL, 0, &arena_find, &index, &found) || found != &test_arenas[3]) return false;
  found = NULL;
  if (mi_forall_suitable_arenas(&test_heap, NULL, 0, true, -1, false, &arena_find, &index, &found) ||
      found != &test_arenas[3]) return false;
  if (mi_forall_suitable_arenas(&test_heap, NULL, 0, true, -1, false, &arena_find, &index, NULL)) return false;

  test_arenas[3].is_exclusive = true;
  if (!mi_forall_suitable_arenas(&test_heap, NULL, 0, true, -1, false, &arena_find, &index, &found) || found != NULL) return false;
  const size_t absent = 6;
  found = &test_arenas[0];
  if (!mi_forall_arenas(&test_heap, NULL, 0, &arena_find, &absent, &found) || found != NULL) return false;
  arena_setup(0);
  found = &test_arenas[0];
  if (!mi_forall_arenas(&test_heap, NULL, 0, &arena_find, &index, &found) || found != NULL) return false;
  found = &test_arenas[0];
  return (mi_forall_suitable_arenas(&test_heap, NULL, 0, true, -1, false, &arena_find, &index, &found) && found == NULL);
}

#if MI_PAGE_META_IS_ALIGNED
static bool test_arena_oversized_alloc(void) {
  void* warm = mi_malloc(64);
  if (warm == NULL) return false;
  mi_free(warm);
  mi_subproc_t* subproc = mi_theap_subproc(mi_theap_get_default());
  const size_t arena_count = mi_arenas_get_count(subproc);
  const size_t size = mi_arena_max_object_size() + MI_ARENA_SLICE_SIZE;
  bool result = true;
  for (size_t i = 0; i < 2; i++) {
    void* p = mi_malloc(size);
    if (p == NULL || mi_arenas_get_count(subproc) != arena_count) { result = false; }
    mi_free(p);
  }
  return result;
}
#endif

#if MI_PAGE_META_IS_SEPARATED && !MI_PAGE_META_IS_ALIGNED
static bool test_arena_page_meta_permutation(void) {
  mi_arena_id_t arena_id;
  if (mi_reserve_os_memory_ex(5 * MI_ARENA_CHUNK_SIZE, false, false, true, &arena_id) != 0) return false;
  mi_arena_t* arena = _mi_arena_from_id(arena_id);
  if (arena == NULL || arena->pages_meta == NULL || arena->slice_count != 5 * MI_BCHUNK_BITS) return false;
  bool seen[5 * MI_BCHUNK_BITS] = { false };
  for (size_t i = 0; i < arena->slice_count; i++) {
    const mi_page_t* entry = mi_arena_page_meta_at_slice(arena, i);
    const size_t idx = (size_t)(entry - arena->pages_meta);
    if (idx >= arena->slice_count || seen[idx] || idx / MI_BCHUNK_BITS != i / MI_BCHUNK_BITS) return false;
    seen[idx] = true;
  }

  mi_heap_t* heap = mi_heap_new_in_arena(arena_id);
  if (heap == NULL) return false;
  void* blocks[MI_BCHUNK_BITS / 4 + 1] = { NULL };
  bool result = true;
  bool crossed_chunk = false;
  for (size_t i = 0; result && i < sizeof(blocks)/sizeof(blocks[0]); i++) {
    blocks[i] = mi_heap_malloc(heap, MI_MEDIUM_PAGE_SIZE / 2);
    if (blocks[i] == NULL) { result = false; break; }
    mi_page_t* page = mi_ptr_page(blocks[i]);
    result = (page != NULL && page->memid.memkind == MI_MEM_ARENA && mi_memid_arena(page->memid) == arena);
    if (!result) break;
    const size_t slice_index = page->memid.mem.arena.slice_index;
    result = (mi_addr(page) == mi_addr(mi_arena_page_meta_at_slice(arena, slice_index)) &&
              mi_arena_page_at_slice(arena, slice_index) == page);
    if (slice_index >= MI_BCHUNK_BITS) crossed_chunk = true;
  }
  for (size_t i = 0; i < sizeof(blocks)/sizeof(blocks[0]); i++) { mi_free(blocks[i]); }
  mi_heap_destroy(heap);
  return (result && crossed_chunk);
}
#endif

#if MI_STATS
static bool test_os_aligned_offset_stats(void) {
  mi_subproc_t* subproc = mi_theap_subproc(mi_theap_get_default());
  const size_t page_size = _mi_os_page_size();
  const size_t alignment = 16 * page_size;
  const size_t size = 2 * alignment;
  const size_t offsets[] = { page_size, page_size + 1, alignment - 1 };
  bool result = true;
  for (size_t commit = 0; commit < 2; commit++) {
    for (size_t i = 0; i < sizeof(offsets)/sizeof(offsets[0]); i++) {
      const int64_t committed = subproc->stats.committed.current;
      const int64_t reserved = subproc->stats.reserved.current;
      mi_memid_t memid;
      void* p = _mi_os_alloc_aligned_at_offset(subproc, size, alignment, offsets[i], commit != 0, false, &memid);
      if (p == NULL) return false;
      result = result && ((mi_addr(p) + offsets[i]) % alignment == 0);
      _mi_os_free(subproc, p, size, memid);
      result = result && subproc->stats.committed.current == committed && subproc->stats.reserved.current == reserved;
    }
  }
  return result;
}
#endif

static bool test_os_canuse_thp(void) {
  const size_t lpsize = _mi_os_large_page_size();
  if (!_mi_os_canuse_large_page(lpsize, lpsize)) return check_skip("no large OS page size");
  mi_subproc_t* subproc = mi_theap_subproc(mi_theap_get_default());
  mi_memid_t memid;
  uint8_t* p = (uint8_t*)_mi_os_alloc_aligned(subproc, 3*lpsize, lpsize, false, false, &memid);
  if (p == NULL) return false;
  const bool result = (!_mi_os_canuse_thp(p, 0) &&
                       !_mi_os_canuse_thp(p, lpsize - 1) &&
                        _mi_os_canuse_thp(p, lpsize) &&
                        _mi_os_canuse_thp(p, lpsize + 1) &&
                       !_mi_os_canuse_thp(p + 1, lpsize - 2) &&
                       !_mi_os_canuse_thp(p + 1, 2*lpsize - 2) &&
                        _mi_os_canuse_thp(p + 1, 2*lpsize - 1));
  _mi_os_free(subproc, p, 3*lpsize, memid);
  return result;
}

static bool test_os_allow_large(void) {
  const long allow_large = mi_option_get(mi_option_allow_large_os_pages);
  mi_option_enable(mi_option_allow_large_os_pages);
  mi_subproc_t* subproc = mi_theap_subproc(mi_theap_get_default());
  const size_t size = mi_align_up(2 * MI_MiB, _mi_os_large_page_size());
  mi_memid_t memid;
  void* p = _mi_os_alloc_aligned(subproc, size, _mi_os_large_page_size(), true, true, &memid);
  mi_option_set(mi_option_allow_large_os_pages, allow_large);
  if (p == NULL) return false;
  bool result = true;
  #if MI_SECURE > 0 && MI_OS_HAS_GUARD_PAGES
  result = !memid.is_pinned;
  #endif
  memset(p, 0x5A, size);
  _mi_os_free(subproc, p, size, memid);
  return result;
}

#if MI_SECURE > 0 && MI_OS_HAS_GUARD_PAGES
static bool record_pinned_commit(bool commit, void* start, size_t size, bool* is_zero, void* arg) {
  MI_UNUSED(commit); MI_UNUSED(start); MI_UNUSED(size); MI_UNUSED(is_zero);
  (*(size_t*)arg)++;
  return false;
}

static bool test_arena_reject_pinned(void) {
  mi_subproc_t* subproc = mi_theap_subproc(mi_theap_get_default());
  const size_t arena_count = mi_arenas_get_count(subproc);
  const size_t size = MI_ARENA_MIN_SIZE;
  mi_memid_t memid;
  void* p = _mi_os_alloc_aligned(subproc, size, MI_ARENA_ALIGNMENT, false, false, &memid);
  if (p == NULL) return false;
  // Leave the memory uncommitted: rejection must not access the supplied area.
  if (mi_manage_os_memory(p, size, true, true, true, -1)) return false;
  mi_arena_id_t arena_id = &test_arenas[0];
  if (mi_manage_os_memory_ex(p, size, true, true, true, -1, true, &arena_id)) return false;
  bool result = (arena_id == NULL);
  size_t commits = 0;
  arena_id = &test_arenas[0];
  if (mi_manage_memory(p, size, false, true, true, -1, true, &record_pinned_commit, &commits, &arena_id)) return false;
  result = (result && arena_id == NULL && commits == 0 && mi_arenas_get_count(subproc) == arena_count);
  _mi_os_free(subproc, p, size, memid);
  return result;
}

static bool test_os_reject_huge_pages(void) {
  mi_subproc_t* subproc = mi_theap_subproc(mi_theap_get_default());
  size_t pages = 1;
  size_t size = 1;
  mi_memid_t memid;
  void* p = _mi_os_alloc_huge_os_pages(subproc, 1, -1, 0, &pages, &size, &memid);
  if (p != NULL) {
    _mi_os_free(subproc, p, size, memid);
    return false;
  }
  if (pages != 0 || size != 0 || memid.memkind != MI_MEM_NONE) return false;
  mi_arena_id_t arena_id = &test_arenas[0];
  if (mi_reserve_huge_os_pages_at_ex(1, -1, 0, true, &arena_id) == 0 || arena_id != NULL) return false;
  return (mi_reserve_huge_os_pages_interleave(1, 1, 0) != 0 &&
          mi_reserve_huge_os_pages_at_ex(0, -1, 0, true, &arena_id) == 0 && arena_id == NULL);
}
#endif

// Large alignments are allocated in an exclusive arena as OS allocation is not possible (issue #1406)
static bool test_arena_huge_aligned_block(mi_arena_id_t arena_id, void* p, size_t alignment) {
  if (p == NULL || !mi_is_aligned(p, alignment) || !mi_arena_contains(arena_id, p)) return false;
  const mi_page_t* page = mi_ptr_page(p);
  return (page != NULL && page->memid.memkind == MI_MEM_ARENA && mi_page_is_singleton(page));
}

static bool test_singleton_align_offset(mi_theap_t* theap, bool arena) {
  const size_t offset = 4096;
  const size_t alignment = 4*MI_PAGE_ALIGN;
  const size_t block_size = MI_PAGE_ALIGN + offset;
  const size_t size = block_size - MI_PADDING_SIZE;
  mi_page_t* page = NULL;
  uint8_t* block = (uint8_t*)_mi_theap_malloc_zero(theap, size, mi_singleton_align(alignment, offset, true, false), &page);
  if (block == NULL) return false;
  uint8_t* p = block + offset;
  mi_page_set_has_interior_pointers(page, true);
  const bool ok = ((page->memid.memkind == MI_MEM_ARENA) == arena && mi_is_aligned(p, alignment) &&
                   mi_ptr_page(block) == page && mi_ptr_page(p) == page && _mi_page_ptr_unalign(page, p) == (mi_block_t*)block &&
                   mi_usable_size(p) >= size - offset && p[0] == 0 && p[size - offset - 1] == 0);
  memset(block, 0, offset);
  memset(p, 0xA5, block_size - MI_PADDING_SIZE - offset);
  mi_free(p);
  return ok;
}

static bool test_arena_huge_aligned(void) {
  const size_t arena_size = 64 * MI_MiB;
  mi_arena_id_t arena_id;
  if (mi_reserve_os_memory_ex(arena_size, false, false, true, &arena_id) != 0) return false;
  mi_heap_t* heap = mi_heap_new_in_arena(arena_id);
  if (heap == NULL) return false;
  bool result = test_singleton_align_offset(_mi_heap_theap(heap), true);
  // repeat to ensure that the unaligned slices are released again
  for (size_t iter = 0; result && iter < 32; iter++) {
    for (size_t alignment = 2*MI_PAGE_MAX_OVERALLOC_ALIGN; result && alignment <= 4*MI_MiB; alignment *= 2) {
      uint8_t* p = (uint8_t*)mi_heap_malloc_aligned(heap, 100, alignment);
      uint8_t* q = (uint8_t*)mi_heap_zalloc_aligned(heap, MI_MiB, alignment);
      result = test_arena_huge_aligned_block(arena_id, p, alignment) && test_arena_huge_aligned_block(arena_id, q, alignment);
      if (result) {
        result = (q[0] == 0 && q[MI_MiB-1] == 0);
        memset(p, 0xA5, 100);
        p = (uint8_t*)mi_heap_realloc_aligned(heap, p, 2*MI_MiB, alignment);
        result = result && test_arena_huge_aligned_block(arena_id, p, alignment) && p[0] == 0xA5 && p[99] == 0xA5;
      }
      mi_free(p);
      mi_free(q);
    }
  }
  // an alignment larger than the arena fails
  if (result) {
    const long show_errors = mi_option_get(mi_option_show_errors);
    mi_option_disable(mi_option_show_errors);
    void* p = mi_heap_malloc_aligned(heap, 100, 2*arena_size);
    mi_option_set(mi_option_show_errors, show_errors);
    result = (p == NULL);
    mi_free(p);
  }
  mi_heap_destroy(heap);
  return result;
}

static mi_heap_t* visit_heap;

static bool allocate_pages(void) {
  if (mi_heap_malloc(visit_heap, 64) == NULL ||
      mi_heap_malloc(visit_heap, 256) == NULL ||
      mi_heap_malloc(visit_heap, 4096) == NULL) return false;
  const long disallow = mi_option_get(mi_option_disallow_arena_alloc);
  mi_option_enable(mi_option_disallow_arena_alloc);
  void* p = mi_heap_malloc(visit_heap, 2 * MI_MiB);
  mi_option_set(mi_option_disallow_arena_alloc, disallow);
  return (p != NULL);
}

typedef struct block_visit_s {
  size_t areas;
  size_t blocks;
  bool stop;
  bool stop_on_block;
} block_visit_t;

static bool block_record(const mi_heap_t* heap, const mi_heap_area_t* area, void* block, size_t block_size, void* arg) {
  MI_UNUSED(heap);
  MI_UNUSED(area);
  MI_UNUSED(block_size);
  block_visit_t* visit = (block_visit_t*)arg;
  if (block == NULL) { visit->areas++; }
  else { visit->blocks++; }
  return (!visit->stop || (visit->stop_on_block && block == NULL));
}

static bool test_heap_visit_stop(void) {
  visit_heap = mi_heap_new();
  if (visit_heap == NULL) return false;
  bool result = mi_run_on_thread(&allocate_pages);
  for (size_t abandoned = 0; result && abandoned < 2; abandoned++) {
    for (size_t mode = 0; result && mode < 3; mode++) {
      block_visit_t visit = { 0, 0, mode != 0, mode == 2 };
      const bool completed = (abandoned == 0
          ? mi_heap_visit_blocks(visit_heap, true, &block_record, &visit)
          : mi_heap_visit_abandoned_blocks(visit_heap, true, &block_record, &visit));
      if (mode == 0) {
        result = (completed && visit.areas == 4 && visit.blocks == 4);
      }
      else {
        result = (!completed && visit.areas == 1 && visit.blocks == (mode == 2 ? 1 : 0));
      }
    }
  }
  mi_heap_destroy(visit_heap);
  visit_heap = NULL;
  return result;
}

#define VISIT_OWNED_BLOCKS 256
static void* owned_blocks[VISIT_OWNED_BLOCKS + 1];

typedef struct owned_visit_s {
  size_t used;
  size_t blocks;
  size_t os_areas;
  size_t arena_areas;
  bool seen[VISIT_OWNED_BLOCKS + 1];
} owned_visit_t;

static bool owned_record(const mi_heap_t* heap, const mi_heap_area_t* area, void* block, size_t block_size, void* arg) {
  MI_UNUSED(block_size);
  owned_visit_t* visit = (owned_visit_t*)arg;
  if (heap != visit_heap) return false;
  if (block == NULL) {
    visit->used += area->used;
    const mi_page_t* page = mi_ptr_page(area->blocks);
    if (page->memid.memkind == MI_MEM_ARENA) { visit->arena_areas++; }
    else { visit->os_areas++; }
    return true;
  }
  for (size_t i = 0; i <= VISIT_OWNED_BLOCKS; i++) {
    if (block == owned_blocks[i]) {
      if (visit->seen[i]) return false;
      visit->seen[i] = true;
      visit->blocks++;
      return true;
    }
  }
  return false;
}

static bool free_owned_blocks(void) {
  for (size_t i = 0; i < VISIT_OWNED_BLOCKS / 4; i++) {
    mi_free(owned_blocks[i]);
    owned_blocks[i] = NULL;
  }
  return true;
}

static bool test_heap_visit_owned_os(bool mixed) {
  const long disallow = mi_option_get(mi_option_disallow_arena_alloc);
  const long retain = mi_option_get(mi_option_page_full_retain);
  const long guarded = mi_option_get(mi_option_guarded_sample_rate);
  mi_option_set(mi_option_page_full_retain, -1);
  mi_option_set(mi_option_guarded_sample_rate, 0);
  mi_option_disable(mi_option_disallow_arena_alloc);
  visit_heap = mi_heap_new();
  bool result = (visit_heap != NULL);
  owned_blocks[VISIT_OWNED_BLOCKS] = (mixed && result ? mi_heap_malloc(visit_heap, 64) : NULL);
  if (mixed && owned_blocks[VISIT_OWNED_BLOCKS] == NULL) result = false;
  mi_option_enable(mi_option_disallow_arena_alloc);
  for (size_t i = 0; result && i < VISIT_OWNED_BLOCKS; i++) {
    owned_blocks[i] = mi_heap_malloc(visit_heap, 4096);
    result = (owned_blocks[i] != NULL);
  }
  if (result) {
    result = (mi_heap_get_theap(visit_heap)->pages[MI_BIN_FULL].first != NULL);
  }
  for (size_t i = 0; result && i < VISIT_OWNED_BLOCKS; i++) {
    result = (mi_thread_id_of(owned_blocks[i]) == mi_heap_get_theap(visit_heap)->tld->thread_id);
  }
  if (result) result = mi_run_on_thread(&free_owned_blocks);
  const size_t expected = VISIT_OWNED_BLOCKS * 3 / 4 + (mixed ? 1 : 0);
  for (size_t mode = 0; result && mode < 2; mode++) {
    owned_visit_t visit = { 0, 0, 0, 0, { false } };
    result = (mi_heap_visit_blocks(visit_heap, mode != 0, &owned_record, &visit) &&
              visit.used == expected && visit.blocks == (mode != 0 ? expected : 0) &&
              visit.os_areas > 0 && visit.os_areas == mi_heap_get_theap(visit_heap)->page_count_os &&
              visit.arena_areas == (mixed ? 1 : 0));
  }
  if (result) {
    block_visit_t visit = { 0, 0, false, false };
    result = (mi_heap_visit_abandoned_blocks(visit_heap, true, &block_record, &visit) &&
              visit.areas == 0 && visit.blocks == 0);
  }
  for (size_t mode = 1; result && mode <= 2; mode++) {
    block_visit_t visit = { 0, 0, true, mode == 2 };
    result = (!mi_heap_visit_blocks(visit_heap, true, &block_record, &visit) &&
              visit.areas == 1 && visit.blocks == (mode == 2 ? 1 : 0));
  }
  mi_option_set(mi_option_disallow_arena_alloc, disallow);
  if (result) result = mi_run_on_thread(&allocate_pages);
  if (result) {
    block_visit_t all = { 0, 0, false, false };
    block_visit_t abandoned = { 0, 0, false, false };
    result = (mi_heap_visit_blocks(visit_heap, true, &block_record, &all) && all.blocks == expected + 4 &&
              mi_heap_visit_abandoned_blocks(visit_heap, true, &block_record, &abandoned) && abandoned.blocks == 4);
  }
  mi_heap_destroy(visit_heap);
  visit_heap = NULL;
  mi_option_set(mi_option_page_full_retain, retain);
  mi_option_set(mi_option_guarded_sample_rate, guarded);
  return result;
}

static bool test_heap_page_count_os(void) {
  const long disallow = mi_option_get(mi_option_disallow_arena_alloc);
  const long guarded = mi_option_get(mi_option_guarded_sample_rate);
  const long reclaim = mi_option_get(mi_option_page_reclaim_on_free);
  mi_option_enable(mi_option_disallow_arena_alloc);
  mi_option_set(mi_option_guarded_sample_rate, 0);
  mi_option_set(mi_option_page_reclaim_on_free, 0);
  mi_heap_t* heap = mi_heap_new();
  mi_theap_t* theap = (heap == NULL ? NULL : mi_heap_get_theap(heap));
  bool result = (theap != NULL && theap->page_count_os == 0);
  if (result) {
    void* p = mi_heap_malloc(heap, 64);
    void* q = mi_heap_malloc(heap, 64);
    void* r = mi_heap_malloc(heap, 256);
    result = (p != NULL && q != NULL && r != NULL);
    if (result) {
      result = (theap->page_count_os == 2);
      mi_free(r);
      mi_heap_collect(heap, true);
      result = (theap->page_count_os == 1 && result);
      _mi_theap_collect_abandon(theap);
      result = (theap->page_count_os == 0 && result);
      mi_free(p); // reclaim the page containing q into the originating theap
      mi_heap_collect(heap, false);
      result = (theap->page_count_os == 1 && result);
      block_visit_t visit = { 0, 0, false, false };
      result = (mi_heap_visit_blocks(heap, true, &block_record, &visit) && visit.blocks == 1 && result);
      mi_free(q);
      mi_heap_collect(heap, true);
      result = (theap->page_count_os == 0 && result);
    }
  }
  mi_heap_destroy(heap);
  mi_option_set(mi_option_disallow_arena_alloc, disallow);
  mi_option_set(mi_option_guarded_sample_rate, guarded);
  mi_option_set(mi_option_page_reclaim_on_free, reclaim);
  return result;
}

static _Atomic(size_t) visit_exit_state;

static bool visit_exit_owner(void) {
  const bool result = allocate_pages();
  mi_atomic_store_release(&visit_exit_state, 1);
  while (mi_atomic_load_acquire(&visit_exit_state) < 2) { _mi_prim_thread_yield(); }
  mi_atomic_store_release(&visit_exit_state, 3);
  return result;
}

static bool exit_record(const mi_heap_t* heap, const mi_heap_area_t* area, void* block, size_t block_size, void* arg) {
  if (mi_atomic_load_acquire(&visit_exit_state) == 1) {
    mi_atomic_store_release(&visit_exit_state, 2);
    while (mi_atomic_load_acquire(&visit_exit_state) < 3) { _mi_prim_thread_yield(); }
    for (size_t i = 0; i < 64; i++) { _mi_prim_thread_yield(); }
  }
  return block_record(heap, area, block, block_size, arg);
}

static bool test_heap_visit_thread_exit(void) {
  const long disallow = mi_option_get(mi_option_disallow_arena_alloc);
  const long guarded = mi_option_get(mi_option_guarded_sample_rate);
  mi_option_set(mi_option_guarded_sample_rate, 0);
  bool result = true;
  for (size_t i = 0; result && i < 32; i++) {
    mi_option_set(mi_option_disallow_arena_alloc, (long)(i % 2));
    visit_heap = mi_heap_new();
    if (visit_heap == NULL) { result = false; break; }
    if (mi_heap_malloc(visit_heap, 128) == NULL) {
      mi_heap_destroy(visit_heap);
      visit_heap = NULL;
      result = false;
      break;
    }
    mi_atomic_store_release(&visit_exit_state, 0);
    mi_thread_fun_args_t args = { &visit_exit_owner, false };
    #ifdef _WIN32
    HANDLE thread = CreateThread(NULL, 0, &mi_win_thread_entry, &args, 0, NULL);
    const bool started = (thread != NULL);
    #else
    pthread_t thread;
    const bool started = (pthread_create(&thread, NULL, &mi_pthread_entry, &args) == 0);
    #endif
    if (started) {
      while (mi_atomic_load_acquire(&visit_exit_state) == 0) { _mi_prim_thread_yield(); }
      block_visit_t visit = { 0, 0, false, false };
      result = (mi_heap_visit_blocks(visit_heap, true, &exit_record, &visit) && visit.blocks == 5);
      if (mi_atomic_load_acquire(&visit_exit_state) == 1) mi_atomic_store_release(&visit_exit_state, 2);
      #ifdef _WIN32
      WaitForSingleObject(thread, INFINITE);
      CloseHandle(thread);
      #else
      pthread_join(thread, NULL);
      #endif
      visit.blocks = visit.areas = 0;
      result = (result && args.result &&
                mi_heap_visit_abandoned_blocks(visit_heap, true, &block_record, &visit) && visit.blocks == 4);
    }
    else {
      result = false;
    }
    mi_heap_destroy(visit_heap);
    visit_heap = NULL;
  }
  mi_option_set(mi_option_disallow_arena_alloc, disallow);
  mi_option_set(mi_option_guarded_sample_rate, guarded);
  return result;
}

#define VISIT_FREED_COUNT 100
static void* visit_freed_blocks[VISIT_FREED_COUNT];

static bool allocate_visit_freed_blocks(void) {
  for (size_t i = 0; i < VISIT_FREED_COUNT; i++) {
    visit_freed_blocks[i] = mi_heap_malloc(visit_heap, 64);
    if (visit_freed_blocks[i] == NULL) return false;
  }
  return true;
}

// Visit an abandoned page after another thread freed some of its blocks
// (these must not be visited even if the page's free list is not empty).
static bool test_heap_visit_abandoned_freed(void) {
  const long reclaim = mi_option_get(mi_option_page_reclaim_on_free);
  const long guarded = mi_option_get(mi_option_guarded_sample_rate);
  mi_option_set(mi_option_page_reclaim_on_free, -1);
  mi_option_set(mi_option_guarded_sample_rate, 0);
  visit_heap = mi_heap_new();
  bool result = (visit_heap != NULL && mi_run_on_thread(&allocate_visit_freed_blocks));
  if (result) {
    for (size_t i = 0; i < VISIT_FREED_COUNT; i += 2) { mi_free(visit_freed_blocks[i]); }
    block_visit_t visit = { 0, 0, false, false };
    result = (mi_heap_visit_blocks(visit_heap, true, &block_record, &visit) && visit.blocks == VISIT_FREED_COUNT/2);
  }
  if (visit_heap != NULL) { mi_heap_destroy(visit_heap); }
  visit_heap = NULL;
  mi_option_set(mi_option_page_reclaim_on_free, reclaim);
  mi_option_set(mi_option_guarded_sample_rate, guarded);
  return result;
}

static bool test_theap_collect_detached(void) {
  mi_theap_t* const theap = mi_theap_get_default();
  mi_subproc_t* const subproc = theap->tld->subproc;
  int* p = NULL;
  bool result = false;
  mi_lock(&subproc->theap_meta_lock) {
    p = (int*)mi_theap_malloc(subproc->theap_meta, sizeof(int));
    if (p != NULL) {
      *p = 42;
      mi_theap_collect(subproc->theap_meta, false);
      mi_theap_collect(subproc->theap_meta, true);
      result = (*p == 42 && mi_thread_id_of(p) == 0);
    }
  }
  mi_free(p);
  return result;
}

static mi_heap_t* thread_id_heap;
static void* thread_id_blocks[3];
static size_t thread_id_owner;

static bool read_thread_ids(void) {
  for (size_t i = 0; i < 3; i++) {
    const uint8_t* p = (const uint8_t*)thread_id_blocks[i];
    if (mi_thread_id_of(p) != thread_id_owner ||
        mi_thread_id_of(p + sizeof(size_t)) != thread_id_owner ||
        mi_thread_id_of(p + 2 * sizeof(size_t)) != thread_id_owner) return false;
  }
  return (mi_thread_id_of((const uint8_t*)thread_id_blocks[2] + MI_SMALL_SIZE_MAX - sizeof(size_t)) == thread_id_owner);
}

static bool allocate_thread_id_blocks(void) {
  thread_id_blocks[0] = mi_heap_malloc(thread_id_heap, 256);
  thread_id_blocks[1] = mi_heap_malloc(thread_id_heap, 256);
  thread_id_blocks[2] = mi_heap_malloc_aligned_at(thread_id_heap, 2 * MI_SMALL_SIZE_MAX, 64, sizeof(size_t));
  if (thread_id_blocks[0] == NULL || thread_id_blocks[1] == NULL || thread_id_blocks[2] == NULL) return false;
  thread_id_owner = mi_heap_get_theap(thread_id_heap)->tld->thread_id;
  return (read_thread_ids() && mi_run_on_thread(&read_thread_ids));
}

static bool test_thread_id_of(bool os_pages, long reclaim_mode) {
  const long disallow = mi_option_get(mi_option_disallow_arena_alloc);
  const long guarded = mi_option_get(mi_option_guarded_sample_rate);
  const long reclaim = mi_option_get(mi_option_page_reclaim_on_free);
  mi_option_set(mi_option_disallow_arena_alloc, (os_pages ? 1 : 0));
  mi_option_set(mi_option_guarded_sample_rate, 0);
  mi_option_set(mi_option_page_reclaim_on_free, reclaim_mode);
  thread_id_heap = mi_heap_new();
  mi_option_set(mi_option_page_reclaim_on_free, (reclaim_mode == 1 ? -1 : 1));
  mi_theap_t* theap = (thread_id_heap == NULL ? NULL : mi_heap_get_theap(thread_id_heap));
  bool result = (theap != NULL && mi_thread_id_of(NULL) == 0 &&
                 theap->allow_page_reclaim == (reclaim_mode >= 0));
  for (size_t i = 0; i < 3; i++) { thread_id_blocks[i] = NULL; }
  if (result) result = mi_run_on_thread(&allocate_thread_id_blocks);
  if (result) {
    const mi_page_t* page = mi_ptr_page(thread_id_blocks[0]);
    result = (mi_page_thread_id(page) == (os_pages ? MI_THREAD_ID_ABANDONED : MI_THREAD_ID_ABANDONED_MAPPED));
    for (size_t i = 0; i < 3; i++) {
      result = (mi_thread_id_of(thread_id_blocks[i]) == 0 &&
                mi_thread_id_of((const uint8_t*)thread_id_blocks[i] + 2 * sizeof(size_t)) == 0 && result);
    }
    mi_free(thread_id_blocks[0]); // only the heap's creation-time mode can permit cross-thread reclaim
    mi_heap_collect(thread_id_heap, false);
    thread_id_blocks[0] = NULL;
    const size_t expected_owner = (reclaim_mode == 1 ? theap->tld->thread_id : 0);
    result = (mi_thread_id_of(thread_id_blocks[1]) == expected_owner &&
              mi_thread_id_of(thread_id_blocks[2]) == 0 && result);
  }
  for (size_t i = 0; i < 3; i++) {
    mi_free(thread_id_blocks[i]);
    thread_id_blocks[i] = NULL;
  }
  mi_heap_destroy(thread_id_heap);
  thread_id_heap = NULL;
  mi_option_set(mi_option_disallow_arena_alloc, disallow);
  mi_option_set(mi_option_guarded_sample_rate, guarded);
  mi_option_set(mi_option_page_reclaim_on_free, reclaim);
  return result;
}

static bool test_theap_delete_owner(void) {
  mi_theap_t* const main = mi_theap_get_default();
  mi_tld_t* const tld = main->tld;
  bool result = true;
  for (size_t cached = 0; result && cached < 2; cached++) {
    mi_heap_t* heap = mi_heap_new();
    if (heap == NULL) return false;
    mi_theap_t* theap = mi_heap_get_theap(heap);
    int* p = (int*)mi_theap_malloc(theap, sizeof(int));
    int* q = (int*)mi_theap_malloc(main, sizeof(int));
    result = (p != NULL && q != NULL);
    if (result) {
      *p = 42;
      *q = 43;
      mi_free(mi_theap_malloc(theap, 4096)); // include an empty retired page
      mi_theap_set_default(theap);
      if (cached == 0) {
        // Reach the statistics update threshold during quiescent abandonment.
        for (size_t i = 0; i < 0x8000; i++) {
          mi_free(mi_theap_malloc(theap, sizeof(int)));
        }
        mi_theap_quiescent_abandon(theap);
        result = (theap->page_count == 0 && theap->tld == tld &&
                  mi_theap_get_default() == theap && mi_heap_get_theap(heap) == theap &&
                  *p == 42 && mi_thread_id_of(p) == 0 && result);
        mi_free(mi_malloc(4096));
      }
      mi_theap_delete(main);
      result = (mi_theap_get_default() == theap && main->tld == tld &&
                *q == 43 && mi_thread_id_of(q) == 0 && result);
      result = (mi_heap_get_theap(cached ? heap : mi_heap_main()) != NULL && result);
      mi_theap_delete(theap);
      result = (mi_theap_get_default() == main && main->tld == tld &&
                heap->theaps == NULL && *p == 42 && mi_heap_of(p) == heap &&
                mi_thread_id_of(p) == 0 && result);
      block_visit_t visit = { 0, 0, false, false };
      result = (mi_heap_visit_abandoned_blocks(heap, true, &block_record, &visit) &&
                visit.blocks == 1 && result);
      theap = mi_heap_get_theap(heap);
      int* r = (int*)mi_heap_malloc(heap, sizeof(int));
      result = (r != NULL && theap->tld == tld && mi_heap_of(r) == heap && result);
      mi_free(r);
      mi_theap_delete(theap);
    }
    mi_free(p);
    mi_free(q);
    mi_heap_destroy(heap);
  }
  mi_theap_delete(main);
  void* p = mi_malloc(64);
  result = (p != NULL && mi_theap_get_default() == main && main->tld == tld && result);
  mi_free(p);
  return result;
}

#define CLEANUP_BLOCKS 64
static mi_heap_t* cleanup_heap;
static mi_theap_t* cleanup_theap;
static void* cleanup_blocks[CLEANUP_BLOCKS];
static _Atomic(size_t) cleanup_state;

static bool abandon_owner(void) {
  cleanup_theap = mi_heap_get_theap(cleanup_heap);
  mi_theap_set_default(cleanup_theap);
  bool result = true;
  for (size_t i = 0; i < CLEANUP_BLOCKS; i++) {
    cleanup_blocks[i] = mi_malloc(4096);
    if (cleanup_blocks[i] == NULL) { result = false; }
    else { memset(cleanup_blocks[i], (int)i, 4096); }
  }
  mi_free(mi_malloc(128));
  result = (mi_heap_get_theap(cleanup_heap) == cleanup_theap && result);
  mi_atomic_store_release(&cleanup_state, 1);
  while (mi_atomic_load_acquire(&cleanup_state) < 2) { _mi_prim_thread_yield(); }
  result = (cleanup_theap->page_count == 0 && cleanup_theap->page_count_os == 0 &&
            mi_theap_get_default() == cleanup_theap && mi_heap_get_theap(cleanup_heap) == cleanup_theap && result);
  void* p = mi_malloc(64);
  void* q = mi_theap_malloc(cleanup_theap, 128);
  void* r = mi_heap_malloc(cleanup_heap, 256);
  result = (p != NULL && q != NULL && r != NULL && mi_heap_of(p) == cleanup_heap &&
            mi_heap_of(q) == cleanup_heap && mi_heap_of(r) == cleanup_heap && result);
  mi_free(p);
  mi_free(q);
  mi_free(r);
  return result; // leave the default set to exercise automatic thread cleanup
}

static bool test_theap_abandon_foreign(void) {
  cleanup_heap = mi_heap_new();
  if (cleanup_heap == NULL) return false;
  mi_theap_t* const local = mi_heap_get_theap(cleanup_heap);
  int* p = (int*)mi_theap_malloc(local, sizeof(int));
  if (p != NULL) { *p = 42; }
  mi_atomic_store_release(&cleanup_state, 0);
  mi_thread_fun_args_t args = { &abandon_owner, false };
  #ifdef _WIN32
  HANDLE thread = CreateThread(NULL, 0, &mi_win_thread_entry, &args, 0, NULL);
  const bool started = (thread != NULL);
  #else
  pthread_t thread;
  const bool started = (pthread_create(&thread, NULL, &mi_pthread_entry, &args) == 0);
  #endif
  bool result = (p != NULL && started);
  if (started) {
    while (mi_atomic_load_acquire(&cleanup_state) < 1) { _mi_prim_thread_yield(); }
    result = (cleanup_theap->pages[MI_BIN_FULL].first != NULL && result);
    mi_free(cleanup_blocks[0]); // collect a pending cross-thread free during abandonment
    mi_heap_collect(cleanup_heap, false);
    cleanup_blocks[0] = NULL;
    mi_theap_quiescent_abandon(cleanup_theap);
    mi_theap_quiescent_abandon(cleanup_theap);
    block_visit_t visit = { 0, 0, false, false };
    result = (mi_heap_visit_blocks(cleanup_heap, true, &block_record, &visit) &&
              visit.blocks == CLEANUP_BLOCKS && mi_heap_get_theap(cleanup_heap) == local &&
              p != NULL && *p == 42 && mi_thread_id_of(p) == local->tld->thread_id && result);
    for (size_t i = 1; i < CLEANUP_BLOCKS; i++) {
      const uint8_t* block = (const uint8_t*)cleanup_blocks[i];
      result = (block != NULL && block[0] == i && block[4095] == i &&
                mi_thread_id_of(block) == 0 && result);
    }
    mi_atomic_store_release(&cleanup_state, 2);
    #ifdef _WIN32
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    #else
    pthread_join(thread, NULL);
    #endif
    result = (args.result && cleanup_heap->theaps == local && local->hnext == NULL && result);
    for (size_t i = 0; i < CLEANUP_BLOCKS; i++) { mi_free(cleanup_blocks[i]); }
  }
  mi_free(p);
  mi_heap_destroy(cleanup_heap);
  cleanup_heap = NULL;
  cleanup_theap = NULL;
  return result;
}

static bool cleanup_set_default;  // the owner restores the main theap instead of deleting its theap

static bool delete_owner(void) {
  mi_theap_t* const main = mi_theap_get_default();
  mi_theap_t* const theap = mi_heap_get_theap(cleanup_heap);
  cleanup_blocks[0] = mi_theap_malloc(theap, 64);
  const bool allocated = (cleanup_blocks[0] != NULL);
  mi_theap_set_default(theap);
  const bool cached = (mi_heap_get_theap(mi_heap_main()) != NULL); // the default is deliberately not protected by the cache
  mi_atomic_store_release(&cleanup_state, 1);
  while (mi_atomic_load_acquire(&cleanup_state) < 2) { _mi_prim_thread_yield(); }
  if (cleanup_set_default) { mi_theap_set_default(NULL); }  // can run while another thread deletes or destroys the heap of `theap`
                      else { mi_theap_delete(theap); }
  const bool restored = (!cleanup_set_default || _mi_theap_default() == main);  // check before `mi_malloc` can restore the main theap
  mi_atomic_store_release(&cleanup_state, 3);
  void* p = mi_malloc(32);
  const bool result = (allocated && cached && restored && p != NULL && mi_theap_get_default() == main && mi_heap_of(p) == mi_heap_main());
  mi_free(p);
  return result;
}

static bool test_theap_delete_heap_race(void) {
  bool result = true;
  for (size_t i = 0; result && i < 96; i++) {
    cleanup_set_default = (i >= 48);
    cleanup_heap = mi_heap_new();
    if (cleanup_heap == NULL) return false;
    mi_atomic_store_release(&cleanup_state, 0);
    mi_thread_fun_args_t args = { &delete_owner, false };
    #ifdef _WIN32
    HANDLE thread = CreateThread(NULL, 0, &mi_win_thread_entry, &args, 0, NULL);
    const bool started = (thread != NULL);
    #else
    pthread_t thread;
    const bool started = (pthread_create(&thread, NULL, &mi_pthread_entry, &args) == 0);
    #endif
    if (started) {
      while (mi_atomic_load_acquire(&cleanup_state) < 1) { _mi_prim_thread_yield(); }
      if (i % 3 != 0) { mi_atomic_store_release(&cleanup_state, 2); }
      if (i % 3 == 2) {
        while (mi_atomic_load_acquire(&cleanup_state) < 3) { _mi_prim_thread_yield(); }
      }
      if (i % 2 == 0) { mi_heap_destroy(cleanup_heap); }
                 else { mi_heap_delete(cleanup_heap); }
      if (i % 3 == 0) { mi_atomic_store_release(&cleanup_state, 2); }
      #ifdef _WIN32
      WaitForSingleObject(thread, INFINITE);
      CloseHandle(thread);
      #else
      pthread_join(thread, NULL);
      #endif
      result = args.result;
      if (i % 2 != 0) { mi_free(cleanup_blocks[0]); }
    }
    else {
      mi_heap_destroy(cleanup_heap);
      result = false;
    }
    cleanup_heap = NULL;
  }
  return result;
}

static bool test_theap_cleanup(bool os_pages) {
  const long disallow = mi_option_get(mi_option_disallow_arena_alloc);
  const long guarded = mi_option_get(mi_option_guarded_sample_rate);
  const long retain = mi_option_get(mi_option_page_full_retain);
  mi_option_set(mi_option_disallow_arena_alloc, (os_pages ? 1 : 0));
  mi_option_set(mi_option_guarded_sample_rate, 0);
  mi_option_set(mi_option_page_full_retain, -1);
  const bool result = (mi_run_on_thread(&test_theap_delete_owner) &&
                       test_theap_abandon_foreign() && test_theap_delete_heap_race());
  mi_option_set(mi_option_disallow_arena_alloc, disallow);
  mi_option_set(mi_option_guarded_sample_rate, guarded);
  mi_option_set(mi_option_page_full_retain, retain);
  return result;
}

#if MI_FREE_IS_CHECKED
static bool test_page_capacity_size(bool os_pages) {
  const long disallow = mi_option_get(mi_option_disallow_arena_alloc);
  const long guarded = mi_option_get(mi_option_guarded_sample_rate);
  mi_option_set(mi_option_disallow_arena_alloc, (os_pages ? 1 : 0));
  mi_option_set(mi_option_guarded_sample_rate, 0);
  mi_heap_t* heap = mi_heap_new();
  void* blocks[256] = { NULL };
  mi_page_t* first_page = NULL;
  size_t initial_size = 0;
  bool result = (heap != NULL);
  for (size_t i = 0; result && i < 256; i++) {
    blocks[i] = mi_heap_malloc(heap, 64);
    if (blocks[i] == NULL) { result = false; break; }
    mi_page_t* page = mi_ptr_page(blocks[i]);
    const size_t capacity_size = mi_atomic_load_relaxed(&page->capacity_size);
    if (i == 0) {
      first_page = page;
      initial_size = capacity_size;
    }
    result = (capacity_size > 0 &&
              (size_t)(mi_addr(blocks[i]) - mi_addr(mi_page_start(page))) < capacity_size);
  }
  if (result) {
    result = (mi_atomic_load_relaxed(&first_page->capacity_size) > initial_size);
  }
  for (size_t i = 0; i < 256; i++) {
    if (blocks[i] == NULL) continue;
    size_t bsize = 0;
    mi_ufree(blocks[i], &bsize);
    result = (bsize > 0 && result);
  }
  mi_heap_destroy(heap);
  mi_option_set(mi_option_disallow_arena_alloc, disallow);
  mi_option_set(mi_option_guarded_sample_rate, guarded);
  return result;
}
#endif

static void mi_cdecl record_free_list_error(int err, void* arg) {
  if (err == EFAULT) { (*(size_t*)arg)++; }
}

static bool record_free_list_block(const mi_heap_t* heap, const mi_heap_area_t* area, void* block, size_t size, void* arg) {
  MI_UNUSED(heap); MI_UNUSED(area); MI_UNUSED(block); MI_UNUSED(size);
  (*(size_t*)arg)++;
  return true;
}

static bool test_free_list_cycle(bool collect, bool self_cycle) {
  const long guarded = mi_option_get(mi_option_guarded_sample_rate);
  mi_option_set(mi_option_guarded_sample_rate, 0);
  mi_heap_t* heap = mi_heap_new();
  void* p = (heap == NULL ? NULL : mi_heap_malloc(heap, 64));
  void* q = (heap == NULL ? NULL : mi_heap_malloc(heap, 64));
  void* live = (heap == NULL ? NULL : mi_heap_malloc(heap, 64));
  bool result = (p != NULL && q != NULL && live != NULL);
  if (result) {
    mi_page_t* page = mi_ptr_page(p);
    result = (page == mi_ptr_page(q) && page == mi_ptr_page(live) && page->free != NULL);
    if (result) {
      mi_free(p);
      mi_free(q);
      if (!collect) { _mi_page_free_collect(page, true); }
      mi_block_t* head = (collect ? page->local_free : page->free);
      mi_block_t* link = (self_cycle ? head : mi_block_next(page, head));
      mi_block_t* saved_next = mi_block_next(page, link);
      mi_block_t* saved_free = page->free;
      mi_block_set_next(page, link, head);
      size_t errors = 0;
      size_t visited = 0;
      mi_heap_area_t area;
      _mi_heap_area_init(&area, page);
      mi_register_error(&record_free_list_error, &errors);
      if (collect) {
        // the cycle is cut and the local free list is appended in front of the free list
        _mi_page_free_collect(page, true);
        result = (page->local_free == NULL && page->free == head);
        mi_block_t* const second = (self_cycle ? saved_next : link);
        mi_block_set_next(page, head, second);
        mi_block_set_next(page, second, saved_free);
      }
      else {
        result = (_mi_theap_area_visit_blocks(&area, page, &record_free_list_block, &visited) &&
                  visited == (size_t)page->capacity - (self_cycle ? 1 : 2));
        mi_block_set_next(page, link, saved_next);
      }
      mi_register_error(NULL, NULL);
      result = (errors == (collect ? 1 : 0) && result);
      _mi_page_free_collect(page, true);
      visited = 0;
      result = (_mi_theap_area_visit_blocks(&area, page, &record_free_list_block, &visited) && visited == 1 && result);
    }
  }
  mi_heap_destroy(heap);
  mi_option_set(mi_option_guarded_sample_rate, guarded);
  return result;
}

#if MI_PAC
// Corrupt the (signed) page map entry of a pointer and check that the lookup fails with EFAULT
static bool test_page_map_tamper(void) {
  void* p = mi_malloc(64);
  if (p == NULL) return false;
  mi_page_t* const page = _mi_safe_ptr_page(p);
  size_t sub_idx;
  const size_t idx = mi_page_map_index(p, &sub_idx);
  mi_page_submap_t* const sub = mi_page_map_at(mi_page_map(), idx);
  _Atomic(mi_ptr_signed_t)* const entry = &sub->page_metas[sub_idx];
  const mi_ptr_signed_t saved = mi_atomic_load_relaxed(entry);
  size_t errors = 0;
  mi_register_error(&record_free_list_error, &errors);
  bool result = (page != NULL && mi_submap_at(sub, sub_idx) == page);
  mi_atomic_store_relaxed(entry, (mi_ptr_signed_t)page);        // a raw pointer
  result = (_mi_safe_ptr_page(p) == NULL && result);
  mi_atomic_store_relaxed(entry, mi_ptr_sign(page, mi_addr(entry + 1)));  // validly signed for the next slot
  result = (_mi_safe_ptr_page(p) == NULL && result);
  mi_atomic_store_relaxed(entry, saved);
  result = (_mi_safe_ptr_page(p) == page && result);
  mi_register_error(NULL, NULL);
  mi_free(p);
  return (result && errors == 2);
}
#endif

static bool test_collect_self_cycle(void)      { return test_free_list_cycle(true, true); }
static bool test_collect_two_block_cycle(void) { return test_free_list_cycle(true, false); }

// In secure mode an `EFAULT` error always aborts (even if the error handler returns),
// so then check that the test aborts in a child process instead.
#if MI_SECURE && !defined(_WIN32)
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
static bool test_efault(bool (*test)(void)) {
  #if !MI_SECURE
  return test();
  #elif defined(_WIN32)
  MI_UNUSED(test);
  return true;  // skip
  #else
  fflush(NULL);
  const pid_t pid = fork();
  if (pid == 0) { test(); _exit(0); }
  int status = 0;
  return (pid > 0 && waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
  #endif
}

static bool test_os_extend(void) {
  if (!mi_process_get_sealed_once()->os_mem_config.has_partial_free || _mi_os_has_memtag()) return true;
  mi_subproc_t* const subproc = _mi_subproc_main();
  const size_t unit = _mi_os_page_size();
  mi_memid_t memid;
  uint8_t* const p = (uint8_t*)_mi_os_alloc_aligned(subproc, 3*unit, unit, false, false, &memid);
  if (p==NULL) return false;
  bool ok = _mi_os_try_extend(subproc, &memid, 0, 3*unit, 3*unit);
  if (ok) {
    p[unit] = 42;
    mi_memid_t first = _mi_memid_create_os(p, unit, unit, false, false);
    ok = (!_mi_os_try_extend(subproc, &first, unit, 2*unit, 2*unit) &&
          mi_memid_os_size(first) == unit && p[unit] == 42);
  }
  _mi_os_free(subproc, p, 3*unit, memid);
  return ok;
}

// Extending beyond the reservation reserves up to `reserve_end` but commits only up to `new_end`.
static bool test_os_extend_reserve(void) {
  if (!mi_process_get_sealed_once()->os_mem_config.has_partial_free || _mi_os_has_memtag()) return true;
  mi_subproc_t* const subproc = _mi_subproc_main();
  const size_t unit = _mi_os_page_size();
  mi_memid_t memid;
  uint8_t* const p = (uint8_t*)_mi_os_alloc_aligned(subproc, 4*unit, unit, true, false, &memid);
  if (p==NULL) return false;
  _mi_os_free(subproc, p + unit, 3*unit, _mi_memid_create_os(p + unit, 3*unit, 3*unit, false, false));
  mi_memid_t first = _mi_memid_create_os(p, unit, unit, false, false);
  const bool ok = (_mi_os_try_extend(subproc, &first, unit, 2*unit, 4*unit) &&
                   mi_memid_os_size(first) == 4*unit && mi_memid_os_committed(first) == 2*unit);
  if (ok) { p[2*unit - 1] = 42; }
  _mi_os_free(subproc, p, mi_memid_os_size(first), first);
  return ok;
}


/* ------------------------------------------------------------
   Arena page info validation (defense-in-depth against a corrupt arena struct)
------------------------------------------------------------ */

// Valid page info must be accepted (a real arena page maps back through the validated
// lookup), while corrupt arena structs are rejected without ever being dereferenced.
static bool test_arena_page_info_valid(void) {
  mi_arena_id_t arena_id;
  if (mi_reserve_os_memory_ex(2 * MI_ARENA_CHUNK_SIZE, false /*commit*/, false /*allow_large*/, true /*exclusive*/, &arena_id) != 0) {
    return check_skip("cannot reserve an arena");
  }
  mi_arena_t* const arena = _mi_arena_from_id(arena_id);
  if (arena == NULL) return false;

  bool result = true;

  // a valid arena accepts every slice index inside its area (and rejects indices outside it)
  if (!_mi_arena_page_info_is_valid(arena, 0) || !_mi_arena_page_info_is_valid(arena, arena->slice_count - 1)) result = false;
  if (_mi_arena_page_info_is_valid(arena, arena->slice_count) || _mi_arena_page_info_is_valid(arena, arena->slice_count + 1000)) result = false;
  if (_mi_arena_page_info_is_valid(NULL, 0)) result = false;

  // a real page in the arena is reachable through the validated lookup
  mi_heap_t* const heap = mi_heap_new_in_arena(arena_id);
  if (heap == NULL) {
    result = false;
  }
  else {
    void* block = mi_heap_malloc(heap, MI_MEDIUM_PAGE_SIZE / 2);
    if (block == NULL) {
      result = false;
    }
    else {
      mi_page_t* const page = mi_ptr_page(block);
      if (page == NULL || page->memid.memkind != MI_MEM_ARENA || mi_memid_arena(page->memid) != arena) {
        result = false;
      }
      else {
        const size_t slice_index = page->memid.mem.arena.slice_index;
        if (!_mi_arena_page_info_is_valid(arena, slice_index) || mi_arena_page_at_slice(arena, slice_index) != page) result = false;
      }
      mi_free(block);
    }
    mi_heap_destroy(heap);
  }

  // corrupt slice counts must be bounded before deriving the area/meta sizes (otherwise they wrap)
  const size_t slice_count = arena->slice_count;
#if !MI_PAGE_META_IS_ALIGNED
  const size_t area_size = _mi_size_of_slices(slice_count);
#endif
  mi_arena_t corrupt = *arena;
  corrupt.slice_count = 0;
  if (_mi_arena_page_info_is_valid(&corrupt, 0)) result = false;
#if MI_INTPTR_SIZE == 8
  corrupt.slice_count = (size_t)0x100000000ULL;       // 2^32 slices (> MI_ARENA_MAX_SIZE / MI_ARENA_SLICE_SIZE = 262144 slices)
  if (_mi_arena_page_info_is_valid(&corrupt, 5)) result = false;
  corrupt.slice_count = (size_t)0x200000000000000ULL; // the area size wraps to 512 bytes: containment would pass under wrap-around
  if (_mi_arena_page_info_is_valid(&corrupt, 5)) result = false;
#else
  // on 32-bit no wrapping slice count is representable; just check an oversized count
  corrupt.slice_count = (MI_ARENA_MAX_SIZE / MI_ARENA_SLICE_SIZE) + 1;
  if (_mi_arena_page_info_is_valid(&corrupt, 5)) result = false;
#endif
  corrupt.slice_count = slice_count;

#if MI_PAGE_META_IS_ALIGNED
  // the page pointer is derived at MI_PAGE_META_ALIGNMENT aligned offsets: an arena whose
  // area is not aligned there must be rejected (real arena's are always aligned)
  mi_arena_t unaligned = *arena;
  unaligned.start = (uint8_t*)(mi_addr(arena->start) + 1);
  if (_mi_arena_page_info_is_valid(&unaligned, 5)) result = false;
  // a valid aligned arena has `pages_meta == NULL`, but a corrupt value is rejected anyway
  mi_arena_t junk = *arena;
  junk.pages_meta = (mi_page_t*)(uintptr_t)0xffffffffd2f6ee75;  // kernel-half junk value
  if (_mi_arena_page_info_is_valid(&junk, 5)) result = false;
#else
  // foreign, oversized, unaligned, or junk meta arrays must be rejected (without being dereferenced)
  uint8_t* foreign = (uint8_t*)mi_malloc_aligned(MI_ARENA_SLICE_SIZE, MI_SIZE_SIZE);
  if (foreign == NULL) result = false;
  else {
    mi_arena_t bad = *arena;
    bad.pages_meta = (mi_page_t*)foreign;
    if (_mi_arena_page_info_is_valid(&bad, 5)) result = false;
    bad.pages_meta = (mi_page_t*)(mi_addr(arena->start) + area_size - (slice_count / 2) * sizeof(mi_page_t));  // array runs past the end of the area
    if (_mi_arena_page_info_is_valid(&bad, 5)) result = false;
    bad.pages_meta = (mi_page_t*)(mi_addr(arena->pages_meta) + 1);                                          // unaligned meta array
    if (_mi_arena_page_info_is_valid(&bad, 5)) result = false;
    bad.pages_meta = (mi_page_t*)(uintptr_t)0xffffffffd2f6ee75;                                             // kernel-half junk value
    if (_mi_arena_page_info_is_valid(&bad, 5)) result = false;
    mi_free(foreign);
  }
#endif

  return result;
}

// Invalid page info must never be dereferenced: in a release build (or MI_DEBUG <= 1)
// `mi_arena_page_at_slice` returns NULL and the claim fails safely, while debug builds
// (MI_DEBUG > 1) abort on the assertion -- check either outcome in a child process.
static bool test_arena_page_at_slice_invalid_child(void) {
#if defined(_WIN32) || defined(__EMSCRIPTEN__) || defined(__wasi__)
  return check_skip("no fork support");
#else
  const bool expect_abort = (MI_DEBUG > 1);
  fflush(NULL);
  const pid_t pid = fork();
  if (pid < 0) return false;
  if (pid == 0) {
    mi_arena_t arena;
    mi_memzero(&arena, sizeof(arena));
    arena.start       = (uint8_t*)(uintptr_t)0x1000;   // bogus area (never dereferenced by the validation)
    arena.slice_count = 64;
    arena.pages_meta  = (mi_page_t*)(uintptr_t)0xffffffffd2f6ee75;
    if (mi_arena_page_at_slice(&arena, 5) != NULL) _exit(3);
    _exit(0);
  }
  int status = 0;
  if (waitpid(pid, &status, 0) != pid) return false;
  if (expect_abort) return (WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
  return (WIFEXITED(status) && WEXITSTATUS(status) == 0);
#endif
}

// The failed-claim contract used by the arena claim visitor: a first claim succeeds,
// a second concurrent claim fails and the owned bit stays set.
static bool test_page_claim_ownership_twice(void) {
  mi_page_t page;
  mi_memzero(&page, sizeof(page));
  mi_atomic_store_relaxed(&page.xthread_free, 0);
  if (!mi_page_claim_ownership(&page)) return false;
  if (mi_page_claim_ownership(&page)) return false;
  if ((mi_atomic_load_relaxed(&page.xthread_free) & 1) != 1) return false;
  mi_atomic_store_relaxed(&page.xthread_free, 0);
  return mi_page_claim_ownership(&page);
}

static bool claim_reject_visitor(size_t slice_index, void* arg, bool* keep_set) {
  MI_UNUSED(slice_index); MI_UNUSED(arg);
  *keep_set = true;   // as for a concurrent free, or for corrupt arena page info
  return false;
}

// A failed claim with `keep_set == true` must leave the abandoned bit set
// (otherwise the unabandon wait would never stop and the page could be lost).
static bool test_bitmap_failed_claim_keeps_bit(void) {
  const size_t bits = MI_BCHUNK_BITS;
  mi_bitmap_t* bitmap = (mi_bitmap_t*)mi_malloc_aligned(mi_bitmap_size(bits, NULL), MI_BCHUNK_SIZE);
  if (bitmap == NULL) return false;
  mi_bitmap_init(bitmap, bits, false);
  mi_bitmap_set(bitmap, 10);
  size_t idx = 0;
  const bool claimed = mi_bitmap_try_find_and_claim(bitmap, 0, &idx, &claim_reject_visitor, NULL);
  const bool ok = (!claimed && mi_bitmap_is_set(bitmap, 10));
  mi_free(bitmap);
  return ok;
}


int main(void) {
  CHECK("os-extend-preserves-neighbor", test_os_extend());
  CHECK("os-extend-reserve", test_os_extend_reserve());
  CHECK("os-canuse-thp", test_os_canuse_thp());
  CHECK("os-allow-large", test_os_allow_large());
  #if MI_SECURE > 0 && MI_OS_HAS_GUARD_PAGES
  CHECK("arena-reject-pinned", test_arena_reject_pinned());
  CHECK("os-reject-huge-pages", test_os_reject_huge_pages());
  #endif
  #if MI_STATS
  CHECK("os-aligned-offset-stats", test_os_aligned_offset_stats());
  #endif
  #if MI_PAGE_META_IS_ALIGNED
  CHECK("arena-oversized-alloc", test_arena_oversized_alloc());
  #endif
  CHECK("arena-huge-aligned", test_arena_huge_aligned());
  CHECK("os-singleton-align-offset", test_singleton_align_offset(mi_theap_get_default(), false));
  #if MI_PAGE_META_IS_SEPARATED && !MI_PAGE_META_IS_ALIGNED
  CHECK("arena-page-meta-permutation", test_arena_page_meta_permutation());
  #endif
  CHECK("arena-page-info-valid", test_arena_page_info_valid());
  CHECK("arena-page-info-invalid-child", test_arena_page_at_slice_invalid_child());
  CHECK("page-claim-ownership-twice", test_page_claim_ownership_twice());
  CHECK("bitmap-failed-claim-keeps-bit", test_bitmap_failed_claim_keeps_bit());
  #if MI_PAC
  CHECK("page-map-tamper", test_efault(&test_page_map_tamper));
  #endif
  CHECK("collect-self-cycle", test_efault(&test_collect_self_cycle));
  CHECK("collect-two-block-cycle", test_efault(&test_collect_two_block_cycle));
  CHECK("visit-self-cycle", test_free_list_cycle(false, true));
  CHECK("visit-two-block-cycle", test_free_list_cycle(false, false));
  #if MI_FREE_IS_CHECKED
  CHECK("page-capacity-size-arena", test_page_capacity_size(false));
  CHECK("page-capacity-size-os", test_page_capacity_size(true));
  #endif
  CHECK_THREADS("theap-cleanup-arena", test_theap_cleanup(false));
  CHECK_THREADS("theap-cleanup-os", test_theap_cleanup(true));
  CHECK("theap-collect-detached", test_theap_collect_detached());
  CHECK_THREADS("theap-collect-detached-thread", mi_run_on_thread(&test_theap_collect_detached));
  CHECK_THREADS("thread-id-of-arena", test_thread_id_of(false, 1));
  CHECK_THREADS("thread-id-of-os", test_thread_id_of(true, 1));
  CHECK_THREADS("reclaim-on-free-snapshot-disabled", test_thread_id_of(false, -1));
  CHECK_THREADS("reclaim-on-free-snapshot-origin-only", test_thread_id_of(false, 0));
  CHECK("arena-order", test_arena_order());
  CHECK("arena-filter", test_arena_filter());
  CHECK("arena-stop", test_arena_stop());
  CHECK("arena-snapshot", test_arena_snapshot());
  CHECK("arena-result", test_arena_result());
  CHECK_THREADS("heap-visit-stop", test_heap_visit_stop());
  CHECK_THREADS("heap-visit-owned-os", test_heap_visit_owned_os(false));
  CHECK_THREADS("heap-visit-owned-os-mixed", test_heap_visit_owned_os(true));
  CHECK("heap-page-count-os", test_heap_page_count_os());
  CHECK_THREADS("heap-visit-thread-exit", test_heap_visit_thread_exit());
  CHECK_THREADS("heap-visit-abandoned-freed", test_heap_visit_abandoned_freed());
  return print_test_summary();
}
