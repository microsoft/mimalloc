/* ----------------------------------------------------------------------------
Copyright (c) 2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

/* Grow arrays with `realloc` up to a large size, linearly (+1 MiB) and geometrically (x1.5);
   with copying, linear growth takes quadratic time while extendable memory avoids most copies.

   usage: mimalloc-test-remap [mi|reserve|std] [lin|geo|both] [max-MiB ...]
   - mi:      grow with `mi_realloc` (default)
   - reserve: as `mi` but start with `mi_malloc_reserve` reserving the maximum size
   - std:     grow with the C library `realloc` (only in `mimalloc-test-remap-std` which does not link mimalloc;
              use `DYLD_INSERT_LIBRARIES` or `LD_PRELOAD` to compare allocators)
   The arrays are grown round-robin (so they cannot simply all expand in place), and each
   size is repeated for at least 0.2s.
*/
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#ifndef MI_TEST_REMAP_STD
#define MI_TEST_REMAP_STD 0
#endif
#if !MI_TEST_REMAP_STD
#include <mimalloc.h>
#endif

#define MIB         ((size_t)1 << 20)
#define ARRAYS      2
#define GEO_START   (64*1024)

typedef void* (realloc_fun_t)(void* p, size_t newsize);
typedef void* (reserve_fun_t)(size_t size, size_t reserve_size);

typedef struct alloc_s {
  const char*    name;
  realloc_fun_t* realloc_fun;
  reserve_fun_t* reserve_fun;
  void (*free_fun)(void*);
} alloc_t;

static double now_secs(void) {
  #if defined(_WIN32)
  return (double)clock() / CLOCKS_PER_SEC;  // wall time on Windows (and msvcrt lacks timespec_get)
  #else
  struct timespec t;
  timespec_get(&t, TIME_UTC);
  return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
  #endif
}

static size_t next_size(size_t size, size_t max_size, bool linear) {
  if (size >= max_size) return 0;
  const size_t next = (linear ? size + MIB : (size == 0 ? GEO_START : size + size/2));
  return (next > max_size ? max_size : next);
}

static uint8_t fill_value(size_t offset) {
  return (uint8_t)(1 + ((offset / GEO_START) % 251));
}

// Grow `ARRAYS` arrays round-robin up to `max_size`; returns the number of moves or SIZE_MAX on error.
static size_t grow(const alloc_t* alloc, size_t max_size, bool linear, size_t* reallocs) {
  uint8_t* arrays[ARRAYS] = { NULL };
  size_t moves = 0;
  size_t size = 0;
  for (size_t newsize = next_size(0, max_size, linear); newsize != 0; size = newsize, newsize = next_size(newsize, max_size, linear)) {
    for (size_t i = 0; i < ARRAYS; i++) {
      uint8_t* const p = (uint8_t*)(arrays[i] == NULL && alloc->reserve_fun != NULL ? alloc->reserve_fun(newsize, max_size) : alloc->realloc_fun(arrays[i], newsize));
      if (p == NULL) { fprintf(stderr, "%s: out of memory at %zu MiB\n", alloc->name, newsize / MIB); return SIZE_MAX; }
      if (arrays[i] != NULL) {
        (*reallocs)++;
        if (p != arrays[i]) { moves++; }
        if (p[0] != fill_value(0) || p[size-1] != fill_value(size-1)) { fprintf(stderr, "%s: corrupted contents at %zu MiB\n", alloc->name, size / MIB); return SIZE_MAX; }
      }
      for (size_t ofs = size, end; ofs < newsize; ofs = end) {
        end = (ofs/GEO_START + 1) * GEO_START;  // fill per aligned chunk
        if (end > newsize) { end = newsize; }
        memset(p + ofs, fill_value(ofs), end - ofs);
      }
      arrays[i] = p;
    }
  }
  for (size_t i = 0; i < ARRAYS; i++) { alloc->free_fun(arrays[i]); }
  return moves;
}

static int run(const alloc_t* alloc, bool linear, size_t max_mib) {
  const size_t max_size = max_mib * MIB;
  size_t rounds = 0;
  size_t moves = 0;
  size_t reallocs = 0;
  const double start = now_secs();
  do {  // repeat for at least 0.2s
    const size_t m = grow(alloc, max_size, linear, &reallocs);
    if (m == SIZE_MAX) return 1;
    moves += m;
    rounds++;
  } while (now_secs() - start < 0.2);
  const double elapsed = now_secs() - start;
  printf("%-7s %-3s %5zu MiB: %10.1f us/round, %6zu rounds, %5.1f%% moved (%zu of %zu reallocs)\n",
         alloc->name, (linear ? "lin" : "geo"), max_mib, 1e6 * elapsed / (double)rounds, rounds,
         (reallocs == 0 ? 0.0 : 100.0 * (double)moves / (double)reallocs), moves, reallocs);
  return 0;
}

int main(int argc, char** argv) {
  static const size_t default_sizes[] = { 1, 4, 8, 16, 32, 64, 256, 1024 };
  const char* mode   = (argc > 1 ? argv[1] : (MI_TEST_REMAP_STD ? "std" : "mi"));
  const char* growth = (argc > 2 ? argv[2] : "both");
  static const alloc_t allocs[] = {
    #if MI_TEST_REMAP_STD
    { "std", &realloc, NULL, &free },
    #else
    { "mi", &mi_realloc, NULL, &mi_free },
    { "reserve", &mi_realloc, &mi_malloc_reserve, &mi_free },
    #endif
  };
  const alloc_t* alloc = NULL;
  for (size_t i = 0; i < sizeof(allocs)/sizeof(allocs[0]); i++) {
    if (strcmp(mode, allocs[i].name) == 0) { alloc = &allocs[i]; }
  }
  if (alloc == NULL) {
    fprintf(stderr, "usage: %s [mi|reserve|std] [lin|geo|both] [max-MiB ...]\n", argv[0]);
    return 1;
  }
  const bool lin = (strcmp(growth, "geo") != 0);
  const bool geo = (strcmp(growth, "lin") != 0);
  const size_t count = (argc > 3 ? (size_t)(argc - 3) : sizeof(default_sizes)/sizeof(default_sizes[0]));
  int err = 0;
  for (size_t g = 0; g < 2 && err == 0; g++) {
    const bool linear = (g == 0);
    if (linear ? !lin : !geo) continue;
    for (size_t i = 0; i < count && err == 0; i++) {
      const size_t max_mib = (argc > 3 ? (size_t)strtoul(argv[3 + i], NULL, 10) : default_sizes[i]);
      if (max_mib == 0) { fprintf(stderr, "invalid size: %s\n", argv[3 + i]); return 1; }
      if (linear && argc <= 3 && max_mib > 256) continue;  // bound the quadratic cost of copying
      err = run(alloc, linear, max_mib);
    }
  }
  return err;
}
