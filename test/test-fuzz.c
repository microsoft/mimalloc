/* ----------------------------------------------------------------------------
Copyright (c) 2024-2026, Nathaniel Brough, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

/* ----------------------------------------------------------------------------
libFuzzer harness: interprets the input as a sequence of allocation operations
on a fresh heap, and checks alignment, usable size, zero-initialization, and
that block contents are preserved.
Build with `-DMI_DEBUG_FUZZ=ON` (and preferably `-DMI_TRACK=ASAN`), and run as:
`mimalloc-test-fuzz -max_total_time=60 <corpus-dir>`
-----------------------------------------------------------------------------*/

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <mimalloc.h>

#define FUZZ_SLOTS        (256)
#define FUZZ_MAX_SIZE_LOG (22)     // allocate at most 4 MiB per operation
#define FUZZ_MAX_ALIGN_LOG (22)

typedef enum fuzz_op_e {
  OP_MALLOC,
  OP_ZALLOC,
  OP_CALLOC,
  OP_MALLOCN,
  OP_MALLOC_ALIGNED,
  OP_ZALLOC_ALIGNED,
  OP_REALLOC,
  OP_REALLOCN,
  OP_REALLOCF,
  OP_REALLOC_ALIGNED,
  OP_EXPAND,
  OP_FREE,
  OP_COLLECT,
  OP_COUNT
} fuzz_op_t;

typedef struct fuzz_slot_s {
  uint8_t* p;
  size_t   size;
  uint8_t  fill;
} fuzz_slot_t;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); abort(); } } while(0)

// Read input bytes (or zeros when the input is exhausted)
typedef struct fuzz_input_s {
  const uint8_t* data;
  size_t         len;
} fuzz_input_t;

static uint8_t read_u8(fuzz_input_t* in) {
  if (in->len == 0) return 0;
  in->len--;
  return *in->data++;
}

// log-uniform size distribution
static size_t read_size(fuzz_input_t* in) {
  const size_t log = read_u8(in) % (FUZZ_MAX_SIZE_LOG + 1);
  size_t v = read_u8(in);
  v = (v << 8) | read_u8(in);
  v = (v << 8) | read_u8(in);
  return (v & (((size_t)1 << log) - 1));
}

// compare in chunks with memcmp as a byte loop is slow with comparison tracing
static bool is_filled(const uint8_t* p, size_t size, uint8_t c) {
  static uint8_t pattern[4096];
  memset(pattern, c, (size < sizeof(pattern) ? size : sizeof(pattern)));
  for (size_t i = 0; i < size; i += sizeof(pattern)) {
    const size_t n = (size - i < sizeof(pattern) ? size - i : sizeof(pattern));
    if (memcmp(p + i, pattern, n) != 0) return false;
  }
  return true;
}

static void check_block(const uint8_t* p, size_t size, size_t align) {
  CHECK(p != NULL);
  CHECK(((uintptr_t)p % align) == 0);
  CHECK(mi_usable_size(p) >= size);
}

static void slot_fill(fuzz_slot_t* slot, uint8_t* p, size_t size, uint8_t fill) {
  slot->p = p;
  slot->size = size;
  slot->fill = fill;
  memset(p, fill, size);
}

static void slot_check(const fuzz_slot_t* slot) {
  CHECK(is_filled(slot->p, slot->size, slot->fill));
}

int LLVMFuzzerTestOneInput(const uint8_t* data, size_t len) {
  fuzz_input_t in = { data, len };
  fuzz_slot_t slots[FUZZ_SLOTS];
  memset(slots, 0, sizeof(slots));
  mi_heap_t* const heap = mi_heap_new();
  CHECK(heap != NULL);
  const bool destroy = ((read_u8(&in) & 1) == 0);

  for (uint8_t fill = 1; in.len > 0; fill = (fill == 255 ? 1 : fill + 1)) {
    const fuzz_op_t op = (fuzz_op_t)(read_u8(&in) % OP_COUNT);
    fuzz_slot_t* const slot = &slots[read_u8(&in)];
    const size_t size = read_size(&in);
    const uint8_t extra = read_u8(&in);
    const size_t align = (size_t)1 << (extra % (FUZZ_MAX_ALIGN_LOG + 1));
    const size_t count = 1 + (extra % 32);
    const size_t elem_size = size / count;
    uint8_t* p = NULL;

    if (slot->p == NULL) {
      // allocate
      switch (op) {
        case OP_MALLOC: p = (uint8_t*)mi_heap_malloc(heap, size); check_block(p, size, 1); break;
        case OP_ZALLOC: p = (uint8_t*)mi_heap_zalloc(heap, size); check_block(p, size, 1); CHECK(is_filled(p, size, 0)); break;
        case OP_CALLOC:
          p = (uint8_t*)mi_heap_calloc(heap, count, elem_size); check_block(p, count*elem_size, 1);
          CHECK(is_filled(p, count*elem_size, 0));
          break;
        case OP_MALLOCN: p = (uint8_t*)mi_heap_mallocn(heap, count, elem_size); check_block(p, count*elem_size, 1); break;
        case OP_MALLOC_ALIGNED: p = (uint8_t*)mi_heap_malloc_aligned(heap, size, align); check_block(p, size, align); break;
        case OP_ZALLOC_ALIGNED:
          p = (uint8_t*)mi_heap_zalloc_aligned(heap, size, align); check_block(p, size, align);
          CHECK(is_filled(p, size, 0));
          break;
        default: break;
      }
      if (p != NULL) {
        const size_t psize = (op == OP_CALLOC || op == OP_MALLOCN ? count*elem_size : size);
        slot_fill(slot, p, psize, fill);
      }
    }
    else {
      // reallocate or free
      slot_check(slot);
      const size_t keep = (size < slot->size ? size : slot->size);
      switch (op) {
        case OP_REALLOC: p = (uint8_t*)mi_heap_realloc(heap, slot->p, size); check_block(p, size, 1); break;
        case OP_REALLOCN:
          p = (uint8_t*)mi_heap_reallocn(heap, slot->p, count, elem_size); check_block(p, count*elem_size, 1);
          break;
        case OP_REALLOCF: p = (uint8_t*)mi_heap_reallocf(heap, slot->p, size); check_block(p, size, 1); break;
        case OP_REALLOC_ALIGNED: p = (uint8_t*)mi_heap_realloc_aligned(heap, slot->p, size, align); check_block(p, size, align); break;
        case OP_EXPAND:  // can fail even if it fits (e.g. for a profiled block)
          p = (uint8_t*)mi_expand(slot->p, size);
          if (p != NULL) { CHECK(p == slot->p); check_block(p, size, 1); }
          break;
        case OP_FREE: mi_free(slot->p); slot->p = NULL; break;
        case OP_COLLECT: mi_heap_collect(heap, (extra & 1) != 0); break;
        default: break;
      }
      if (p != NULL) {
        const size_t psize = (op == OP_REALLOCN ? count*elem_size : size);
        CHECK(is_filled(p, (keep < psize ? keep : psize), slot->fill));
        slot_fill(slot, p, psize, fill);
      }
    }
  }

  for (size_t i = 0; i < FUZZ_SLOTS; i++) {
    if (slots[i].p != NULL) {
      slot_check(&slots[i]);
      if (!destroy) { mi_free(slots[i].p); }
    }
  }
  if (destroy) { mi_heap_destroy(heap); }
          else { mi_heap_delete(heap); }
  return 0;
}
