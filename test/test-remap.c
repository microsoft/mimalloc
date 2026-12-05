/* ----------------------------------------------------------------------------
Copyright (c) 2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

/* Grow arrays with `realloc` in fixed steps up to a large size; with copying this takes quadratic time
   while extendable memory avoids the copy (by remapping).

   usage: mimalloc-test-remap [mi|remap|std] [max-MiB] [step-KiB] [arrays]
   - mi:    grow with `mi_realloc` (default) (use `MIMALLOC_REMAP_THRESHOLD=0` to disable remapping)
   - remap: as `mi` but start with `mi_malloc_reserve` reserving the maximum size
   - std:   grow with the C library `realloc` (only in `mimalloc-test-remap-std` which does not link mimalloc)
   The arrays are grown round-robin (so they cannot simply all expand in place).
*/
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#ifndef MI_TEST_REMAP_STD
#define MI_TEST_REMAP_STD 0
#endif
#if !MI_TEST_REMAP_STD
#include <mimalloc.h>
#endif

typedef void* (realloc_fun_t)(void* p, size_t newsize);
typedef void* (reserve_fun_t)(size_t size, size_t reserve_size);

static double now_secs(void) {
  #if defined(_WIN32)
  return (double)clock() / CLOCKS_PER_SEC;  // wall time on Windows (and msvcrt lacks timespec_get)
  #else
  struct timespec t;
  timespec_get(&t, TIME_UTC);
  return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
  #endif
}

static uint8_t step_value(size_t step) {
  return (uint8_t)(1 + (step % 251));
}

static int run(const char* name, realloc_fun_t* realloc_fun, reserve_fun_t* reserve_fun, void (*free_fun)(void*), size_t max_size, size_t step_size, size_t count) {
  uint8_t** arrays = (uint8_t**)calloc(count, sizeof(uint8_t*));
  if (arrays == NULL) return 1;
  const size_t steps = max_size / step_size;
  size_t moves = 0;
  int err = 0;
  const double start = now_secs();
  for (size_t step = 0; step < steps && err == 0; step++) {
    for (size_t i = 0; i < count; i++) {
      const size_t size = step * step_size;
      uint8_t* const p = (uint8_t*)(arrays[i] == NULL && reserve_fun != NULL ? reserve_fun(size + step_size, max_size) : realloc_fun(arrays[i], size + step_size));
      if (p == NULL) { fprintf(stderr, "out of memory at %zu MiB\n", (size + step_size) / (1024*1024)); err = 1; break; }
      if (step > 0 && p != arrays[i]) { moves++; }
      arrays[i] = p;
      memset(p + size, step_value(step), step_size);
    }
  }
  const double elapsed = now_secs() - start;
  // verify the contents
  for (size_t i = 0; i < count && err == 0; i++) {
    for (size_t step = 0; step < steps; step++) {
      const uint8_t* const q = arrays[i] + step*step_size;
      if (q[0] != step_value(step) || q[step_size-1] != step_value(step)) {
        fprintf(stderr, "%s: corrupted contents in array %zu at offset %zu\n", name, i, step*step_size);
        err = 1;
        break;
      }
    }
  }
  for (size_t i = 0; i < count; i++) { free_fun(arrays[i]); }
  free(arrays);
  printf("%-5s: %8.3fs, %zu arrays grown to %zu MiB in %zu KiB steps, %zu moves (of %zu reallocs)\n",
         name, elapsed, count, max_size / (1024*1024), step_size / 1024, moves, count*(steps > 0 ? steps - 1 : 0));
  return err;
}

int main(int argc, char** argv) {
  const char* mode = (argc > 1 ? argv[1] : (MI_TEST_REMAP_STD ? "std" : "mi"));
  const size_t max_mib  = (argc > 2 ? (size_t)strtoul(argv[2], NULL, 10) : 64);
  const size_t step_kib = (argc > 3 ? (size_t)strtoul(argv[3], NULL, 10) : 1024);
  const size_t count    = (argc > 4 ? (size_t)strtoul(argv[4], NULL, 10) : 2);
  if (max_mib == 0 || step_kib == 0 || count == 0 || step_kib > max_mib*1024) {
    fprintf(stderr, "usage: %s [mi|remap|std] [max-MiB] [step-KiB] [arrays]\n", argv[0]);
    return 1;
  }
  const size_t max_size  = max_mib * 1024 * 1024;
  const size_t step_size = step_kib * 1024;
  #if MI_TEST_REMAP_STD
  if (strcmp(mode, "std") == 0)   { return run("std", &realloc, NULL, &free, max_size, step_size, count); }
  fprintf(stderr, "unknown mode: %s (use std)\n", mode);
  #else
  if (strcmp(mode, "mi") == 0)    { return run("mi", &mi_realloc, NULL, &mi_free, max_size, step_size, count); }
  if (strcmp(mode, "remap") == 0) { return run("remap", &mi_realloc, &mi_malloc_reserve, &mi_free, max_size, step_size, count); }
  fprintf(stderr, "unknown mode: %s (use mi or remap; std is in mimalloc-test-remap-std)\n", mode);
  #endif
  return 1;
}
