/* ----------------------------------------------------------------------------
Copyright (c) 2018-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

#error "documentation file only!"


/*! \mainpage

This is the API documentation of the
[mimalloc](https://github.com/microsoft/mimalloc) allocator
(pronounced "me-malloc") -- a
general purpose allocator with excellent [performance](https://github.com/microsoft/mimalloc/blob/dev3/performance.md)
characteristics. Initially
developed by Daan Leijen for the run-time systems of the
[Koka](https://koka-lang.github.io) and [Lean](https://github.com/leanprover/lean) languages.

It is a drop-in replacement for `malloc/free` and can be used in other programs
without code changes, for example, on dynamically linked ELF-based systems (Linux, BSD, etc.):
```
> LD_PRELOAD=/usr/lib/libmimalloc.so  myprogram
```
It also supports dynamic overriding on \ref override_on_windows "Windows".

Notable aspects of the design include:
- __small and consistent__: the core library is about 12k LOC using simple and
  consistent data structures. This makes it very suitable
  to integrate and adapt in other projects. For runtime systems it
  provides hooks for a monotonic _heartbeat_ and deferred freeing (for
  bounded worst-case times with reference counting).
  Partly due to its simplicity, mimalloc has been ported to many systems (Windows, macOS,
  Linux, WASM, various BSD's, Haiku, MUSL, etc) and has excellent support for dynamic overriding.
  At the same time, it is an industrial strength allocator that runs (very) large scale
  distributed services on thousands of machines with excellent worst case latencies.
- __free list sharding__: instead of one big free list (per size class) we have
  many smaller lists per "mimalloc page" which reduces fragmentation and
  increases locality --
  things that are allocated close in time get allocated close in memory.
  (A mimalloc page contains blocks of one size class and is usually 64KiB on a 64-bit system).
- __free list multi-sharding__: the big idea! Not only do we shard the free list
  per mimalloc page, but for each page we have multiple free lists. In particular, there
  is one list for thread-local `free` operations, and another one for concurrent `free`
  operations. Free-ing from another thread can now be a single CAS without needing
  sophisticated coordination between threads. Since there will be
  thousands of separate free lists, contention is naturally distributed over the heap,
  and the chance of contending on a single location will be low -- this is quite
  similar to randomized algorithms like skip lists where adding
  a random oracle removes the need for a more complex algorithm.
- __eager page purging__: when a "page" becomes empty (with increased chance
  due to free list sharding) the memory is marked to the OS as unused (reset or decommitted)
  reducing (real) memory pressure and fragmentation, especially in long running
  programs.
- __secure__: _mimalloc_ can be built in \ref secure_mode "secure mode", adding guard pages,
  randomized allocation, encrypted free lists, etc. to protect against various
  heap vulnerabilities. The performance penalty is usually around 10% on average
  over our benchmarks.
- __first-class heaps__: efficiently create and use multiple heaps to allocate across different regions.
  A heap can be destroyed at once instead of deallocating each object separately.
  v3 has true first-class heaps where one can allocate in a heap from any thread.
- __bounded__: it does not suffer from _blowup_
  (see the [references](https://github.com/microsoft/mimalloc/blob/dev3/performance.md#ref-11)), has bounded worst-case allocation
  times (_wcat_) (upto OS primitives), bounded space overhead (~0.2% meta-data, with low
  internal fragmentation), and has no internal points of contention using only atomic operations.
- __fast__: In our benchmarks (see [Performance](https://github.com/microsoft/mimalloc/blob/dev3/performance.md)),
  _mimalloc_ outperforms other leading allocators (_jemalloc_, _tcmalloc_, _Hoard_, etc),
  and often uses less memory. A nice property is that it does consistently well over a wide range
  of benchmarks. There is also good huge OS page support for larger server programs.

## Versions

There are three maintained versions of mimalloc. These are mostly equal except for
how the OS memory is handled. New development is mostly on v3, while v1 and v2 are maintained
with security and bug fixes.

- __v3__ __recommended__: simplifies the lock-free design of previous versions, and improves sharing of
        memory between threads. On certain large workloads this version may use
        (much) less memory. Also supports true first-class heaps (that can allocate from any thread)
        and has more efficient heap-walking (for the CPython GC for example).
        (release tags: `v3.x`, development branch `dev3`).
- __v2__ __stable legacy__: Uses thread-local segments to reduce fragmentation.
  (release tags: `v2.x`, development branches `dev2` and `main`).
- __v1__ __legacy__: initial design of mimalloc (release tags: `v1.x`, development branch `dev`).
  Send PRs against this version if possible, and otherwise against `dev3`.

## Further Information

You can read more on the design of mimalloc in the
[technical report](https://www.microsoft.com/en-us/research/publication/mimalloc-free-list-sharding-in-action)
which also has detailed benchmark results.
To learn more about the internal implementation of mimalloc, see
[include/mimalloc/types.h](https://github.com/microsoft/mimalloc/blob/dev3/include/mimalloc/types.h).

- \ref build
- \ref using
- \ref environment
- \ref overrides
- \ref security
- \ref tuning
- \ref guarded
- \ref profiling_guide
- \ref tools
- [Performance](https://github.com/microsoft/mimalloc/blob/dev3/performance.md)
- \ref deprecated

&nbsp;

- \ref malloc
- \ref sized
- \ref aligned
- \ref typed
- \ref constantsize
- \ref zeroinit

- \ref heap
- \ref analysis
- \ref arenas
- \ref subproc

- \ref extended
- \ref stats
- \ref profiling
- \ref options
- \ref build_options
- \ref theap
- \ref posix
- \ref cpp

*/


/// \defgroup malloc Basic Allocation
/// The basic allocation interface.
/// \{


/// Free previously allocated memory.
/// The pointer `p` must have been allocated before (or be \a NULL).
/// @param p  pointer to the block that is freed, or \a NULL.
/// See also mi_cfree() for a checked free that validates the pointer
/// before free-ing.
/// @see mi_cfree()
void  mi_free(void* p);

/// Checked `free`: just as mi_free() but always checks if the pointer `p` belongs to our heap
/// @param p  pointer to a block that is freed, or any other arbitrary pointer.
/// This is safe to use when a pointer might be invalid or allocated by
/// another allocator (in which case the pointer is ignored and not freed).
void  mi_cfree(void* p);

/// Allocate \a size bytes.
/// @param size  number of bytes to allocate.
/// @returns pointer to the allocated memory or \a NULL if out of memory.
/// Returns a unique pointer if called with \a size 0.
void* mi_malloc(size_t size);

/// Allocate zero-initialized `size` bytes.
/// @param size The size in bytes.
/// @returns Pointer to newly allocated zero initialized memory,
/// or \a NULL if out of memory.
void* mi_zalloc(size_t size);

/// Allocate zero-initialized \a count elements of \a size bytes.
/// @param count number of elements.
/// @param size  size of each element.
/// @returns pointer to the allocated memory
/// of \a size*\a count bytes, or \a NULL if either out of memory
/// or when `count*size` overflows.
///
/// Returns a unique pointer if called with either \a size or \a count of 0.
/// @see mi_zalloc()
void* mi_calloc(size_t count, size_t size);

/// Re-allocate memory to \a newsize bytes.
/// In __v3__, a non-NULL \a p must belong to the current default heap; otherwise this returns NULL with errno set to EINVAL.
/// @param p  pointer to previously allocated memory (or \a NULL).
/// @param newsize  the new required size in bytes.
/// @returns pointer to the re-allocated memory
/// of \a newsize bytes, or \a NULL if out of memory.
/// If \a NULL is returned, the pointer \a p is not freed.
/// Otherwise the original pointer is either freed or returned
/// as the reallocated result (in case it fits in-place with the
/// new size). If the pointer \a p is \a NULL, it behaves as
/// \a mi_malloc(\a newsize). If \a newsize is larger than the
/// original \a size allocated for \a p, the bytes after \a size
/// are uninitialized.
/// @see mi_reallocf()
void* mi_realloc(void* p, size_t newsize);

/// Try to re-allocate memory to \a newsize bytes _in place_.
/// @param p  pointer to previously allocated memory (or \a NULL).
/// @param newsize  the new required size in bytes.
/// @returns pointer to the re-allocated memory
/// of \a newsize bytes (always equal to \a p),
/// or \a NULL if either out of memory or if
/// the memory could not be expanded in place.
/// If \a NULL is returned, the pointer \a p is not freed.
/// Otherwise the original pointer is returned
/// as the reallocated result since it fits in-place with the
/// new size. If \a newsize is larger than the
/// original \a size allocated for \a p, the bytes after \a size
/// are uninitialized.
void* mi_expand(void* p, size_t newsize);

/// Allocate \a count elements of \a size bytes.
/// @param count The number of elements.
/// @param size The size of each element.
/// @returns A pointer to a block of \a count * \a size bytes, or \a NULL
/// if out of memory or if \a count * \a size overflows.
///
/// If there is no overflow, it behaves exactly like `mi_malloc(count*size)`.
/// @see mi_calloc()
/// @see mi_zallocn()
void* mi_mallocn(size_t count, size_t size);

/// Re-allocate memory to \a count elements of \a size bytes.
/// @param p Pointer to a previously allocated block (or \a NULL).
/// @param count The number of elements.
/// @param size The size of each element.
/// @returns A pointer to a re-allocated block of \a count * \a size bytes, or \a NULL
/// if out of memory or if \a count * \a size overflows.
///
/// If there is no overflow, it behaves exactly like `mi_realloc(p,count*size)`.
/// @see [reallocarray()](<http://man.openbsd.org/reallocarray>) (on BSD)
void* mi_reallocn(void* p, size_t count, size_t size);

/// Re-allocate memory to \a newsize bytes,
/// @param p  pointer to previously allocated memory (or \a NULL).
/// @param newsize  the new required size in bytes.
/// @returns pointer to the re-allocated memory
/// of \a newsize bytes, or \a NULL if out of memory.
///
/// In contrast to mi_realloc(), if \a NULL is returned, the original pointer
/// \a p is freed (if it was not \a NULL itself).
/// Otherwise the original pointer is either freed or returned
/// as the reallocated result (in case it fits in-place with the
/// new size). If the pointer \a p is \a NULL, it behaves as
/// \a mi_malloc(\a newsize). If \a newsize is larger than the
/// original \a size allocated for \a p, the bytes after \a size
/// are uninitialized.
///
/// @see [reallocf](https://www.freebsd.org/cgi/man.cgi?query=reallocf) (on BSD)
void* mi_reallocf(void* p, size_t newsize);


/// Allocate and duplicate a string.
/// @param s string to duplicate (or \a NULL).
/// @returns a pointer to newly allocated memory initialized
/// to string \a s, or \a NULL if either out of memory or if
/// \a s is \a NULL.
///
/// Replacement for the standard [strdup()](http://pubs.opengroup.org/onlinepubs/9699919799/functions/strdup.html)
/// such that mi_free() can be used on the returned result.
char* mi_strdup(const char* s);

/// Allocate and duplicate a string up to \a n bytes.
/// @param s string to duplicate (or \a NULL).
/// @param n maximum number of bytes to copy (excluding the terminating zero).
/// @returns a pointer to newly allocated memory initialized
/// to string \a s up to the first \a n bytes (and always zero terminated),
/// or \a NULL if either out of memory or if \a s is \a NULL.
///
/// Replacement for the standard [strndup()](http://pubs.opengroup.org/onlinepubs/9699919799/functions/strndup.html)
/// such that mi_free() can be used on the returned result.
char* mi_strndup(const char* s, size_t n);

/// Resolve a file path name.
/// @param fname File name.
/// @param resolved_name Should be \a NULL (but can also point to a buffer
///                      of at least \a PATH_MAX bytes).
/// @returns If successful a pointer to the resolved absolute file name, or
/// \a NULL on failure (with \a errno set to the error code).
///
/// If \a resolved_name was \a NULL, the returned result should be freed with
/// mi_free().
///
/// Replacement for the standard [realpath()](http://pubs.opengroup.org/onlinepubs/9699919799/functions/realpath.html)
/// such that mi_free() can be used on the returned result (if \a resolved_name was \a NULL).
char* mi_realpath(const char* fname, char* resolved_name);

/// Return the available bytes in a memory block.
/// @param p Pointer to previously allocated memory (or \a NULL)
/// @returns Returns the available bytes in the memory block, or
/// 0 if \a p was \a NULL.
///
/// The returned size can be
/// used to call \a mi_expand successfully.
/// The returned size is always at least equal to the
/// allocated size of \a p.
///
/// @see [_msize](https://docs.microsoft.com/en-us/cpp/c-runtime-library/reference/msize?view=vs-2017) (Windows)
/// @see [malloc_usable_size](http://man7.org/linux/man-pages/man3/malloc_usable_size.3.html) (Linux)
/// @see mi_good_size()
/// @see mi_allocated_size()
size_t mi_usable_size(void* p);

/// __v3__: Return the full size of the memory block containing \a p.
/// @param p Pointer to previously allocated memory (or \a NULL)
/// @returns Returns the size in bytes of the block that holds \a p, or
/// 0 if \a p was \a NULL.
///
/// This is the size the allocator reserved for \a p, which can be larger
/// than mi_usable_size() (for example due to padding, alignment, or guard pages).
/// Only use mi_usable_size() to determine how many bytes can be written.
///
/// @see mi_usable_size()
size_t mi_allocated_size(const void* p);

/// **experimental**: Return the current owner thread-id of the page containing a live allocation.
/// @param p A mimalloc allocation, or \a NULL.
/// @returns The mimalloc thread id, or 0 for \a NULL, abandoned pages, or
///          pages belonging to a detached thread-local heap. For QSBR heaps
///          (`MI_QSBR`), an abandoned full page still returns its last owner,
///          and other abandoned pages return 0 once their owner abandoned all
///          its pages (e.g. when its thread terminated).
///
/// This is a snapshot of current page ownership, not the original allocating
/// thread. This is mimalloc's internal thread identity scheme, not necessarily the native OS thread-id.
size_t mi_thread_id_of(const void* p);

/// Return the full usable size of the block that an allocation of a given size would use.
/// @param size The minimal required size in bytes.
/// @returns The size `n >= size` that fits in the same block as an allocation of \a size bytes.
///
/// Allocating `n = mi_good_size(size)` bytes instead of \a size uses no more memory,
/// and then `mi_usable_size(mi_malloc(n)) == n`. This can be used to avoid wasted space,
/// for example by growing a buffer to the good size of its new capacity.
///
/// The result is exact for regular allocations, but aligned allocations and guarded
/// allocations can use a larger block.
///
/// @see mi_usable_size()
/// @see mi_umalloc()
size_t mi_good_size(size_t size);

/// \}

// ------------------------------------------------------
// Aligned allocation
// ------------------------------------------------------

/// \defgroup aligned Aligned Allocation
/// Allocating aligned memory blocks.
///
/// Note that `alignment` always follows `size` for consistency with the unaligned
/// allocation API, but unfortunately this differs from `posix_memalign` and `aligned_alloc` in the C library.
///
/// Aligned and unaligned functions can be freely mixed: any pointer returned by mimalloc can be passed
/// to `mi_realloc_aligned` (and `mi_realloc_aligned_at`) with any alignment (and offset), larger or smaller
/// than the one it was originally allocated with. Similarly, pointers from the aligned API can be passed
/// to `mi_free`, `mi_realloc`, `mi_usable_size`, etc.
///
/// \{

/// Allocate \a size bytes aligned by \a alignment.
/// @param size  number of bytes to allocate.
/// @param alignment  the minimal alignment of the allocated memory.
/// @returns pointer to the allocated memory or \a NULL if out of memory,
/// or if the alignment is not a power of 2 (including 0). The \a size is unrestricted
/// (and does not have to be an integral multiple of the \a alignment).
/// The returned pointer is aligned by \a alignment, i.e. `(uintptr_t)p % alignment == 0`.
/// Returns a unique pointer if called with \a size 0.
///
/// Note that `alignment` always follows `size` for consistency with the unaligned
/// allocation API, but unfortunately this differs from `posix_memalign` and `aligned_alloc` in the C library.
///
/// @see [aligned_alloc](https://en.cppreference.com/w/c/memory/aligned_alloc) (in the standard C11 library, with switched arguments!)
/// @see [_aligned_malloc](https://docs.microsoft.com/en-us/cpp/c-runtime-library/reference/aligned-malloc?view=vs-2017) (on Windows)
/// @see [aligned_alloc](http://man.openbsd.org/reallocarray) (on BSD, with switched arguments!)
/// @see [posix_memalign](https://linux.die.net/man/3/posix_memalign) (on Posix, with switched arguments!)
/// @see [memalign](https://linux.die.net/man/3/posix_memalign) (on Linux, with switched arguments!)
void* mi_malloc_aligned(size_t size, size_t alignment);
void* mi_zalloc_aligned(size_t size, size_t alignment);
void* mi_calloc_aligned(size_t count, size_t size, size_t alignment);
void* mi_realloc_aligned(void* p, size_t newsize, size_t alignment);

/// Allocate \a size bytes aligned by \a alignment at a specified \a offset.
/// @param size  number of bytes to allocate.
/// @param alignment  the minimal alignment of the allocated memory at \a offset.
/// @param offset     the offset that should be aligned.
/// @returns pointer to the allocated memory or \a NULL if out of memory,
/// if the alignment is not a power of 2 (including 0), or if the offset is too large (see below).
/// The \a size is unrestricted (and does not have to be an integral multiple of the \a alignment).
/// The returned pointer is aligned at the offset, i.e. `((uintptr_t)p + offset) % alignment == 0`.
/// For alignments larger than the arena slice size (usually 64 KiB, or 32 KiB on 32-bit platforms),
/// the \a offset modulo the \a alignment can be at most the slice size minus 4 KiB (and \a NULL is returned otherwise).
/// Returns a unique pointer if called with \a size 0.
///
/// @see [_aligned_offset_malloc](https://docs.microsoft.com/en-us/cpp/c-runtime-library/reference/aligned-offset-malloc?view=vs-2017) (on Windows)
void* mi_malloc_aligned_at(size_t size, size_t alignment, size_t offset);
void* mi_zalloc_aligned_at(size_t size, size_t alignment, size_t offset);
void* mi_calloc_aligned_at(size_t count, size_t size, size_t alignment, size_t offset);
void* mi_realloc_aligned_at(void* p, size_t newsize, size_t alignment, size_t offset);

/// \}


/// \defgroup typed Typed Macros
/// Typed allocation macros.
/// For example:
/// ```
/// int* p = mi_malloc_tp(int)
/// ```
/// On __v3__ these can improve performance as they use the `mi_<malloc>_csize` api's that
/// in turn can use mi_malloc_small(), mi_free_small(), etc.
/// \{

/// Allocate a block of type \a tp.
/// @param tp The type of the block to allocate.
/// @returns A pointer to an object of type \a tp, or
/// \a NULL if out of memory.
///
/// **Example:**
/// ```
/// int* p = mi_malloc_tp(int)
/// ```
/// Using this is more safe, but can also be more efficient since
/// the allocation size is a compile-time constant.
/// @see mi_malloc_csize()
/// @see mi_malloc_small()
#define mi_malloc_tp(tp)        ((tp*)mi_malloc_csize(sizeof(tp)))

/// Free an object of type \a tp.
/// @param tp The type of the object that is freed.
/// @param p A pointer to an object of type \a tp (or \a NULL )
/// Can be more efficient as it internally uses mi_free_csize()
/// @see mi_free_csize()
/// @see mi_free_small()
#define mi_free_tp(tp,p)        (mi_free_csize(p,sizeof(tp)))

/// Allocate a zero-initialized block of type \a tp.
#define mi_zalloc_tp(tp)        ((tp*)mi_zalloc_csize(sizeof(tp)))

/// Allocate \a count zero-initialized blocks of type \a tp.
#define mi_calloc_tp(tp,count)      ((tp*)mi_calloc(count,sizeof(tp)))

/// Allocate \a count blocks of type \a tp.
#define mi_mallocn_tp(tp,count)     ((tp*)mi_mallocn(count,sizeof(tp)))

/// Re-allocate to \a count blocks of type \a tp.
#define mi_reallocn_tp(p,tp,count)  ((tp*)mi_reallocn(p,count,sizeof(tp)))

/// Re-allocate from \a oldcount to \a newcount blocks of type \a tp, with the new blocks initialized to zero.
#define mi_recalloc_tp(tp,p,oldcount,newcount)  ((tp*)mi_recalloc(p,oldcount,newcount,sizeof(tp)))

/// Allocate a block of type \a tp in a heap \a hp.
#define mi_heap_malloc_tp(tp,hp)        ((tp*)mi_heap_malloc(hp,sizeof(tp)))

/// Allocate a zero-initialized block of type \a tp in a heap \a hp.
#define mi_heap_zalloc_tp(tp,hp)        ((tp*)mi_heap_zalloc(hp,sizeof(tp)))

/// Allocate \a count zero-initialized blocks of type \a tp in a heap \a hp.
#define mi_heap_calloc_tp(tp,hp,count)      ((tp*)mi_heap_calloc(hp,count,sizeof(tp)))

/// Allocate \a count blocks of type \a tp in a heap \a hp.
#define mi_heap_mallocn_tp(tp,hp,count)     ((tp*)mi_heap_mallocn(hp,count,sizeof(tp)))

/// Re-allocate to \a count blocks of type \a tp in a heap \a hp.
#define mi_heap_reallocn_tp(tp,hp,p,count)  ((tp*)mi_heap_reallocn(p,count,sizeof(tp)))

/// Re-allocate from \a oldcount to \a newcount blocks of type \a tp in a heap \a hp, with the new blocks initialized to zero.
#define mi_heap_recalloc_tp(tp,hp,p,oldcount,newcount)  ((tp*)mi_heap_recalloc(hp,p,oldcount,newcount,sizeof(tp)))

/// \}

/// \defgroup constantsize Constant size allocation
/// Inlined definitions for onstant size allocation and freeing.
/// If the size is constant, it can pick statically between
/// mi_malloc() and mi_malloc_small().
/// For example:
/// ```
/// long* p = (long*)mi_malloc_csize(sizeof(long))
/// ```
/// On __v3__ these can improve performance.
/// This is especially useful for compilers and runtimes where the
/// the size is often statically known. These functions can be used
/// even when the size is not constant but then there is no performance benefit.
/// \{

/// @brief __v3__: Allocate a constant size object.
/// @param size A (compile-time) constant size.
/// @return A pointer to an allocated block of size \a size bytes.
/// @see mi_free_csize()
/// @see mi_malloc()
void* mi_malloc_csize(size_t size);

void* mi_zalloc_csize(size_t size);

/// @brief __v3__: Allocate a zero-initialized array of \a count elements of a constant \a size.
/// @param count The number of elements.
/// @param size A (compile-time) constant size of each element.
/// @return A pointer to a zero-initialized block of \a count * \a size bytes,
/// or \a NULL if out of memory or if \a count * \a size overflows.
/// When both \a count and \a size are constant, the overflow check is eliminated at compile time.
/// Free with mi_free_csize() using \a count * \a size as the size.
/// @see mi_zalloc_csize()
/// @see mi_calloc()
void* mi_calloc_csize(size_t count, size_t size);

void* mi_theap_malloc_csize(mi_theap_t* theap, size_t size);

void* mi_theap_zalloc_csize(mi_theap_t* theap, size_t size);

/// @brief __v3__: Free a pointer with a known constant size.
/// @param p The pointer to the allocated block (or \a NULL )
/// @param size The size with which the pointer was allocated.
/// @see mi_malloc_csize()
/// @see mi_free_sized()
void mi_free_csize(void* p, size_t size);

/// @brief __v3__: Free a non-null pointer with a known constant size.
/// @param p The pointer to the allocated block (cannot be \a NULL !)
/// @param size The size with which the pointer was allocated.
/// @see mi_malloc_csize()
/// @see mi_free_sized()
void mi_free_csize_nonnull(void* p, size_t size);

/// __v3__: Free a pointer using its known allocation size and alignment.
/// \a p may be \a NULL. Constant arguments allow selecting the small-free path.
/// @see mi_free_csize()
void mi_free_csize_aligned(void* p, size_t size, size_t aligned);

/// As mi_free_csize_aligned(), but \a p must not be \a NULL.
void mi_free_csize_aligned_nonnull(void* p, size_t size, size_t aligned);

/// \}

/// \defgroup small Small allocations
/// Allocation and freeing of small objects (of at most #MI_SMALL_SIZE_MAX bytes).
/// These are meant for runtime systems that know the size is small, and do not
/// check the size -- use with care!
/// \{

/// Maximum number of machine words allowed for mi_wmalloc_small().
/// A machine word is `sizeof(size_t)` bytes.
#define MI_SMALL_WSIZE_MAX  128

/// Maximum size in bytes allowed for small allocations in
/// #mi_malloc_small, #mi_zalloc_small, #mi_heap_malloc_small, #mi_heap_zalloc_small,
/// #mi_theap_malloc_small, and #mi_theap_zalloc_small (`128*sizeof(size_t)`, or 1 KiB on 64-bit systems).
#define MI_SMALL_SIZE_MAX   (MI_SMALL_WSIZE_MAX*sizeof(size_t))

/// Allocate a small object.
/// @param size The size in bytes, can be at most #MI_SMALL_SIZE_MAX.
/// @returns a pointer to newly allocated memory of at least \a size
/// bytes, or \a NULL if out of memory.
/// This function is meant for use in run-time systems for best
/// performance and does not check if \a size was indeed small -- use
/// with care!
void* mi_malloc_small(size_t size);

/// __v3__: Allocate a small object with its size expressed in machine words.
/// @param wsize The number of words, at most #MI_SMALL_WSIZE_MAX.
/// Each word is `sizeof(size_t)` bytes, not necessarily the size of a pointer.
/// @returns A pointer to newly allocated memory of at least \a wsize times
/// `sizeof(size_t)` bytes, or \a NULL if out of memory.
/// Like mi_malloc_small(), this function is intended for runtime systems and
/// does not check the size bound in release builds. The caller must ensure
/// that \a wsize is small enough.
/// Free the result with mi_free() or mi_free_small().
/// @see mi_malloc_small(), mi_malloc_csize()
void* mi_wmalloc_small(size_t wsize);

/// __v3__: As mi_wmalloc_small(), but zero-initialize the allocation.
/// \a wsize must not exceed #MI_SMALL_WSIZE_MAX.
void* mi_wzalloc_small(size_t wsize);

/// __v3__: Convert a byte size to a number of `sizeof(size_t)` words, rounding up.
/// \a size must not exceed `SIZE_MAX - (sizeof(size_t) - 1)` to avoid overflow.
size_t mi_wsize_from_size(size_t size);

/// Allocate a zero initialized small object.
/// @param size The size in bytes, can be at most #MI_SMALL_SIZE_MAX.
/// @returns a pointer to newly allocated zero-initialized memory of at
/// least \a size bytes, or \a NULL if out of memory.
/// This function is meant for use in run-time systems for best
/// performance and does not check if \a size was indeed small -- use
/// with care!
void* mi_zalloc_small(size_t size);

/// __v3__: Can be used to free an object that was allocated with mi_malloc_small() or
/// any allocation with a size < MI_SMALL_SIZE_MAX()
/// @param p Pointer that was returned from #mi_malloc_small et al. (or \a NULL )
/// @details
/// This function is meant for use in run-time systems for best
/// performance and does not check if the pointer was _indeed_ allocated
/// as a small object -- use with care!
///
/// @see mi_free_small_nonnull()
/// @see mi_malloc_small()
/// @see mi_zalloc_small()
/// @see mi_heap_malloc_small()
/// @see mi_heap_zalloc_small()
/// @see mi_theap_malloc_small()
/// @see mi_theap_zalloc_small()
void mi_free_small(void* p);

/// __v3__: Can be used to free an object that was allocated with mi_malloc_small() or
/// any allocation with a size < MI_SMALL_SIZE_MAX()
/// @param p Pointer that was returned from #mi_malloc_small et al. Cannot be \a NULL !
/// @details
/// This function is meant for use in run-time systems for best
/// performance and does not check if the pointer was _indeed_ allocated
/// as a small object or not NULL -- use with care!
///
/// @see mi_free_small()
/// @see mi_malloc_small()
/// @see mi_zalloc_small()
/// @see mi_heap_malloc_small()
/// @see mi_heap_zalloc_small()
/// @see mi_theap_malloc_small()
/// @see mi_theap_zalloc_small()
void mi_free_small_nonnull(void* p);

/// __v3__: As mi_free_small(), but the block's page must be owned by the calling thread.
/// \a p may be \a NULL. The caller must guarantee both the small size and page ownership.
void mi_free_small_local(void* p);

/// As mi_free_small_local(), but \a p must not be \a NULL.
void mi_free_small_local_nonnull(void* p);

/// \}

/// \defgroup zeroinit Zero initialized re-allocation
/// Re-allocation where the expanded part is initialized to zero.
///
/// __Note__: the previous versions of these functions did not take the old size (or count)
/// and could only be used on memory that was originally allocated with zero initialization
/// (e.g. `mi_calloc`, `mi_zalloc`, etc.). These deprecated functions can still be called by putting
/// parentheses around the function name, e.g. `(mi_rezalloc)(p,newsize)`.
///
/// The re-allocated block preserves the first `min(oldsize,newsize)` bytes of \a p, and
/// the rest of the block is initialized to zero (up to its usable size).
/// The block \a p does not need to be zero initialized, and the old size
/// is clamped to the usable size of \a p (see mi_usable_size()).
///
/// \{

/// Re-allocate memory to \a newsize bytes, with the memory from \a oldsize initialized to zero.
/// @param p Pointer to a previously allocated block (or \a NULL).
/// @param oldsize The old size of \a p (ignored if \a p is \a NULL).
/// @param newsize The new size in bytes.
/// @returns A pointer to a re-allocated block of \a newsize bytes, or \a NULL if out of memory
/// (in which case \a p is not freed).
///
/// If \a p is \a NULL, it behaves as `mi_zalloc(newsize)`.
/// @see mi_realloc()
void* mi_rezalloc(void* p, size_t oldsize, size_t newsize);

/// Re-allocate memory to \a newcount elements of \a size bytes, with the elements from \a oldcount initialized to zero.
/// @param p Pointer to a previously allocated block (or \a NULL).
/// @param oldcount The old number of elements in \a p (ignored if \a p is \a NULL).
/// @param newcount The new number of elements.
/// @param size The size of each element.
/// @returns A pointer to a re-allocated block of \a newcount * \a size bytes, or \a NULL
/// if out of memory or if \a newcount * \a size overflows.
///
/// If there is no overflow, it behaves exactly like `mi_rezalloc(p,oldcount*size,newcount*size)`.
/// @see mi_reallocn()
/// @see [recallocarray()](http://man.openbsd.org/reallocarray) (on BSD).
void* mi_recalloc(void* p, size_t oldcount, size_t newcount, size_t size);

/// As mi_rezalloc() but the returned block is aligned to \a alignment.
void* mi_rezalloc_aligned(void* p, size_t oldsize, size_t newsize, size_t alignment);

/// As mi_rezalloc() but the returned block is aligned by \a alignment at a specified \a offset.
void* mi_rezalloc_aligned_at(void* p, size_t oldsize, size_t newsize, size_t alignment, size_t offset);

/// As mi_recalloc() but the returned block is aligned to \a alignment.
void* mi_recalloc_aligned(void* p, size_t oldcount, size_t newcount, size_t size, size_t alignment);

/// As mi_recalloc() but the returned block is aligned by \a alignment at a specified \a offset.
void* mi_recalloc_aligned_at(void* p, size_t oldcount, size_t newcount, size_t size, size_t alignment, size_t offset);

/// As mi_rezalloc() but allocates in a specific heap.
void* mi_heap_rezalloc(mi_heap_t* heap, void* p, size_t oldsize, size_t newsize);

/// As mi_recalloc() but allocates in a specific heap.
void* mi_heap_recalloc(mi_heap_t* heap, void* p, size_t oldcount, size_t newcount, size_t size);

/// As mi_rezalloc_aligned() but allocates in a specific heap.
void* mi_heap_rezalloc_aligned(mi_heap_t* heap, void* p, size_t oldsize, size_t newsize, size_t alignment);

/// As mi_rezalloc_aligned_at() but allocates in a specific heap.
void* mi_heap_rezalloc_aligned_at(mi_heap_t* heap, void* p, size_t oldsize, size_t newsize, size_t alignment, size_t offset);

/// As mi_recalloc_aligned() but allocates in a specific heap.
void* mi_heap_recalloc_aligned(mi_heap_t* heap, void* p, size_t oldcount, size_t newcount, size_t size, size_t alignment);

/// As mi_recalloc_aligned_at() but allocates in a specific heap.
void* mi_heap_recalloc_aligned_at(mi_heap_t* heap, void* p, size_t oldcount, size_t newcount, size_t size, size_t alignment, size_t offset);

/// \}



/// \defgroup heap Heaps
/// First-class heaps.
/// Heaps allow allocations to be grouped, and for example be
/// destroyed in one go. Heaps can also be associated with
/// a specific allocation arena (`mi_heap_new_in_arena()`).
///
/// __v1__,__v2__: heaps are only semi-first-class and
///    __one can only use heap allocation functions from the thread that created the heap__.
///    (of course, mi_free() can always be used from any thread to free objects from any heap).
///
/// __v3__: heaps are fully first-class and can be used to allocate efficiently from
///    from any thread.
///    In v3, the old v1/v2 heaps still exist but are now called _theaps_ (mi_theap_t()) for
///    thread-local heaps. A v3 heap creates internally such theaps on demand
///    to efficiently allocate without needing taking locks for example.
///
/// The heap argument of the heap functions must be a valid heap: `NULL` is not accepted (use mi_heap_main() for the main heap).
/// (except for mi_unsafe_heap_page_is_under_utilized() where `NULL` matches any heap).
///
/// \{

/// Type of first-class heaps.
///
/// __v1__,__v2__: in mimalloc v1 and v2,
/// a heap can only be used for allocation in
/// the thread that created this heap!
struct mi_heap_s;

/// Type of first-class heaps.
///
/// __v1__,__v2__: in mimalloc v1 and v2,
/// a heap can only be used for allocation in
/// the thread that created this heap!
typedef struct mi_heap_s mi_heap_t;

/// Create a new heap that can be used for allocation.
mi_heap_t* mi_heap_new();

/// Delete a heap, releasing its internal resources but keeping live blocks intact.
/// @param heap The heap to delete.
///
/// Other threads that allocated in the heap (or obtained its theap with mi_heap_get_theap()) should first call
/// mi_thread_heap_release() (or no longer allocate or free in the heap at all).
/// In debug mode, a warning is given for threads that did not release the heap.
///
/// If a thread uses a theap of this heap as its default theap (see mi_theap_set_default()),
/// its default theap reverts to the theap of its main heap after the delete (so mi_malloc() et al.
/// allocate in the main heap again). The same holds for mi_heap_destroy().
///
/// This will release internal resources but not free
/// still allocated blocks in this heap (and these should be
/// `mi_free`'d later on as usual).
///
/// Note: trying to delete the main heap of a subprocess is ignored.
/// @see mi_heap_destroy() for destroying a heap.
/// @see mi_thread_heap_release() for releasing a heap in the current thread.
void mi_heap_delete(mi_heap_t* heap);

/// @brief Release a heap in the calling thread -- promises to not allocate in that heap anymore.
/// @param heap The heap to release in the calling thread.
///
/// After this call, allocation in the heap from this thread returns `NULL`.
/// If using mi_heap_delete() it is recommended to first release the heap in all threads that allocated in it.
/// In particular, for mi_heap_delete() it is not safe if any thread is concurrently freeing (or allocating)
/// in that heap while it is being deleted. However, if each other thread that allocated in the heap
/// (or obtained its theap with mi_heap_get_theap()) first calls mi_thread_heap_release(),
/// it is safe to delete the heap even with concurrent freeing.
/// Using mi_thread_heap_release() is not needed for mi_heap_destroy() (where all blocks are freed) but
/// it is still good practice. Calling this multiple times is allowed.
/// If the theap of \a heap is the default theap of the calling thread, the theap of the main heap
/// becomes the default theap again.
///
/// Note: trying to release the main heap of a subprocess is ignored.
/// @see mi_heap_delete() for deleting a heap.
/// @see mi_heap_destroy() for destroying a heap.
void mi_thread_heap_release(mi_heap_t* heap);

/// Destroy a heap, freeing all its still allocated blocks.
/// @param heap The heap to destroy.
///
/// It is not safe to destroy a heap if other threads are still concurrently
/// allocating or freeing in it!
///
/// Use with care as this will free all blocks still
/// allocated in the heap. However, this can be an
/// efficient way to free all heap memory in one go.
///
/// Note: trying to destroy the main heap of a subprocess is ignored.
/// @see mi_heap_delete() for deleting a heap.
/// @see mi_thread_heap_release() for releasing a heap in the current thread.
void mi_heap_destroy(mi_heap_t* heap);

/// __v1__,__v2__: Set the default heap to use in the current thread for mi_malloc() et al.
/// @param heap  The new default heap.
/// @returns The previous default heap.
/// @see mi_theap_set_default() for __v3__
mi_heap_t* mi_heap_set_default(mi_heap_t* heap);

/// __v1__,__v2__: Get the default heap that is used for mi_malloc() et al. (for the current thread).
/// @returns The current default heap.
/// @see mi_theap_get_default() for __v3__
mi_heap_t* mi_heap_get_default();

/// __v1__,__v2__: Get the backing heap.
/// The _backing_ heap is the initial default heap for
/// a thread and always available for allocations.
/// It cannot be destroyed or deleted
/// except by exiting the thread.
/// @see mi_heap_main() for __v3__
mi_heap_t* mi_heap_get_backing();

/// @brief __v3__: set NUMA affinity for a heap.
/// @param heap the heap which should be associated with a specific numa node.
/// @param numa_node the numa node to associate to (`>=0`)
void mi_heap_set_numa_affinity(mi_heap_t* heap, int numa_node);

/// __v3__: Exclude the first \a preserve bytes of each block from debug filling on allocation and free.
/// This does not prevent allocator metadata, zero-initialization, or security mitigations from changing those bytes.
void mi_heap_set_debug_fill_preserve(mi_heap_t* heap, size_t preserve);

/// @brief __v3__: the main heap (of the current sub-process)
/// @return a pointer to the main heap
/// Every (sub)process has a main heap that cannot be deleted
/// or destroyed until (sub)process exit. If other heaps are
/// deleted their live objects are migrated to the main heap.
mi_heap_t* mi_heap_main(void);

/// @brief __v3__: return the heap that contains the given pointer.
/// @param p Any pointer -- not required to be previously allocated by mimalloc.
/// @return the heap that contains the given pointer, or `NULL` if
/// the pointer does not point into mimalloc allocated memory.
/// This is a constant time efficient function.
mi_heap_t* mi_heap_of(const void* p);

/// @brief __v3__: does a heap contain a specific pointer?
/// @param heap The heap to query.
/// @param p Any pointer -- not required to be previously allocated by mimalloc.
/// This is a constant time efficient function.
bool mi_heap_contains(const mi_heap_t* heap, const void* p);

/// @brief __v3__: is a pointer pointing into mimalloc managed memory?
/// @param p Any pointer -- not required to be previously allocated by mimalloc.
/// This is a constant time efficient function.
bool mi_any_heap_contains(const void* p);


/// __v1__,__v2__: Is a pointer part of our heap?
/// @param p The pointer to check.
/// @returns \a true if this is a pointer into our heap.
/// This function is relatively fast.
/// @deprecated In __v3__, use mi_any_heap_contains().
bool mi_is_in_heap_region(const void* p);

/// __v1__,__v2__: Check if any pointer is part of the default heap of this thread.
/// @param p   Any pointer -- not required to be previously allocated by us.
/// @returns \a true if \a p points to a block in default heap of this thread.
/// Note: expensive function, linear in the pages in the heap.
/// @deprecated In __v3__, use mi_any_heap_contains(); the legacy name checks all heaps, not just the default heap.
bool mi_check_owned(const void* p);

/// __v1__,__v2__: Does a heap contain a pointer to a previously allocated block?
/// @param heap The heap.
/// @param p Pointer to a previously allocated block (in any heap)-- cannot be some
///          random pointer!
/// @returns \a true if the block pointed to by \a p is in the \a heap.
/// @see mi_heap_owned(), mi_heap_contains() for __v3__
bool mi_heap_contains_block(mi_heap_t* heap, const void* p);

/// __v1__,__v2__: Check safely if any pointer is part of a heap.
/// @param heap The heap.
/// @param p   Any pointer -- not required to be previously allocated by us.
/// @returns \a true if \a p points to a block in \a heap.
/// Note: expensive function, linear in the pages in the heap.
/// @see mi_heap_contains_block(), mi_heap_contains() for __v3__
bool mi_heap_check_owned(mi_heap_t* heap, const void* p);

/// Release outstanding resources in a specific heap.
/// This collects the theap of \a heap in the calling thread. If the calling thread does not use \a heap,
/// it only collects heap-wide resources (as in mi_collect()) without creating a theap,
/// so no mi_thread_heap_release() is needed before a mi_heap_delete().
void mi_heap_collect(mi_heap_t* heap, bool force);

/// Allocate in a specific heap.
/// @see mi_malloc()
void* mi_heap_malloc(mi_heap_t* heap, size_t size);

/// Allocate a small object in a specific heap.
/// \a size must be smaller or equal to MI_SMALL_SIZE_MAX().
/// @see mi_malloc_small()
void* mi_heap_malloc_small(mi_heap_t* heap, size_t size);

/// Allocate zero-initialized in a specific heap.
/// @see mi_zalloc()
void* mi_heap_zalloc(mi_heap_t* heap, size_t size);

/// Allocate a small object in a specific heap.
/// \a size must be smaller or equal to MI_SMALL_SIZE_MAX().
/// @see mi_zalloc_small()
void* mi_heap_zalloc_small(mi_heap_t* heap, size_t size);

/// Allocate \a count zero-initialized elements in a specific heap.
/// @see mi_calloc()
void* mi_heap_calloc(mi_heap_t* heap, size_t count, size_t size);

/// Allocate \a count elements in a specific heap.
/// @see mi_mallocn()
void* mi_heap_mallocn(mi_heap_t* heap, size_t count, size_t size);

/// Duplicate a string in a specific heap.
/// @see mi_strdup()
char* mi_heap_strdup(mi_heap_t* heap, const char* s);

/// Duplicate a string of at most length \a n in a specific heap.
/// @see mi_strndup()
char* mi_heap_strndup(mi_heap_t* heap, const char* s, size_t n);

/// Resolve a file path name using a specific \a heap to allocate the result.
/// @see mi_realpath()
char* mi_heap_realpath(mi_heap_t* heap, const char* fname, char* resolved_name);

/// Like mi_realloc(), but a non-NULL \a p must belong to \a heap.
void* mi_heap_realloc(mi_heap_t* heap, void* p, size_t newsize);
void* mi_heap_reallocn(mi_heap_t* heap, void* p, size_t count, size_t size);
void* mi_heap_reallocf(mi_heap_t* heap, void* p, size_t newsize);

void* mi_heap_malloc_aligned(mi_heap_t* heap, size_t size, size_t alignment);
void* mi_heap_malloc_aligned_at(mi_heap_t* heap, size_t size, size_t alignment, size_t offset);
void* mi_heap_zalloc_aligned(mi_heap_t* heap, size_t size, size_t alignment);
void* mi_heap_zalloc_aligned_at(mi_heap_t* heap, size_t size, size_t alignment, size_t offset);
void* mi_heap_calloc_aligned(mi_heap_t* heap, size_t count, size_t size, size_t alignment);
void* mi_heap_calloc_aligned_at(mi_heap_t* heap, size_t count, size_t size, size_t alignment, size_t offset);
void* mi_heap_realloc_aligned(mi_heap_t* heap, void* p, size_t newsize, size_t alignment);
void* mi_heap_realloc_aligned_at(mi_heap_t* heap, void* p, size_t newsize, size_t alignment, size_t offset);

/// \}



/// \defgroup analysis Heap Introspection
/// Walk areas and blocks of the heap at runtime.
///
/// \{


/// An area of heap space contains blocks of a single size.
/// The bytes in freed blocks are `committed - used`.
typedef struct mi_heap_area_s {
  void*  blocks;      ///< start of the area containing heap blocks
  size_t reserved;    ///< bytes reserved for this area
  size_t committed;   ///< current committed bytes of this area
  size_t used;        ///< bytes in use by allocated blocks
  size_t block_size;  ///< size in bytes of one block
  size_t full_block_size; ///< size in bytes of a full block including padding and metadata.
  int    heap_tag;    ///< heap tag associated with this area (see \a mi_heap_new_ex)
} mi_heap_area_t;

/// Visitor function passed to mi_heap_visit_blocks()
/// @returns \a true if ok, \a false to stop visiting (i.e. break)
///
/// This function is always first called for every \a area
/// with \a block as a \a NULL pointer. If \a visit_all_blocks
/// was \a true, the function is then called for every allocated
/// block in that area.
typedef bool (mi_block_visit_fun)(const mi_heap_t* heap, const mi_heap_area_t* area, void* block, size_t block_size, void* arg);

/// Visit all areas and blocks in a heap.
/// @param heap The heap to visit.
/// @param visit_blocks If \a true visits all allocated blocks, otherwise
///                         \a visitor is only called for every heap area.
/// @param visitor This function is called for every area in the heap
///                 (with \a block as \a NULL). If \a visit_all_blocks is
///                 \a true, \a visitor is also called for every allocated
///                 block in every area (with `block!=NULL`).
///                 return \a false from this function to stop visiting early.
/// @param arg Extra argument passed to \a visitor.
/// @returns \a true if all areas and blocks were visited.
///
/// Visits all areas and blocks in the heap.
/// Other threads must not access this heap during the visit: they may not allocate in it,
/// nor free blocks that belong to it (but thread termination is synchronized internally).
/// The visitor itself may allocate and free:
/// - Allocating and freeing in other heaps does not affect the visit: all blocks are visited exactly once.
/// - Allocating in \a heap: all existing blocks are still visited, but blocks allocated during the visit may or may not be visited.
/// - Freeing existing blocks in \a heap: these may or may not have been visited already, but a block is never visited after it is freed.
///   All other blocks are still visited.
/// - The visitor cannot delete or destroy \a heap during the visit (these fail with `EINVAL`).
///
/// When small pages are allocated directly from the OS (with `MIMALLOC_DISALLOW_ARENA_ALLOC`, or when reserving arena memory fails),
/// allocating or freeing in \a heap during the visit may cause blocks to be missed or visited twice.
bool mi_heap_visit_blocks(const mi_heap_t* heap, bool visit_blocks, mi_block_visit_fun* visitor, void* arg);

/// __v3__: Visit only abandoned pages of \a heap, optionally visiting their allocated blocks.
/// The callback rules and synchronization requirements are the same as mi_heap_visit_blocks().
/// @return \a true if the visit completed, or \a false if the visitor stopped it or the arguments were invalid.
bool mi_heap_visit_abandoned_blocks(mi_heap_t* heap, bool visit_blocks, mi_block_visit_fun* visitor, void* arg);

/// __v3__, **experimental**: Test whether an eligible page containing \a p is at most \a perc_threshold percent utilized.
/// \a heap may be \a NULL to match any heap. Full, partially extended, and active allocation pages are excluded.
/// Only the calling thread may access the page during this call.
bool mi_unsafe_heap_page_is_under_utilized(mi_heap_t* heap, void* p, size_t perc_threshold);

/// @brief __v1__,__v2__: Visit all areas and blocks in abandoned heaps.
/// @param subproc_id The sub-process id associated with the abandoned heaps.
/// @param heap_tag Visit only abandoned memory with the specified heap tag, use -1 to visit all abandoned memory.
/// @param visit_blocks If \a true visits all allocated blocks, otherwise
///                         \a visitor is only called for every heap area.
/// @param visitor This function is called for every area in the heap
///                 (with \a block as \a NULL). If \a visit_all_blocks is
///                 \a true, \a visitor is also called for every allocated
///                 block in every area (with `block!=NULL`).
///                 return \a false from this function to stop visiting early.
/// @param arg extra argument passed to the \a visitor.
/// @return \a true if all areas and blocks were visited.
///
/// Note: requires the option mi_option_visit_abandoned() to be set
/// at the start of the program.
bool mi_abandoned_visit_blocks(mi_subproc_id_t subproc_id, int heap_tag, bool visit_blocks, mi_block_visit_fun* visitor, void* arg);

/// \}

// ------------------------------------------------------
// Arenas
// ------------------------------------------------------

/// \defgroup arenas Arenas
/// Arenas are large memory areas (usually 1GiB+) from which mimalloc allocates memory.
/// The arenas are usually allocated on-demand from the OS but can be reserved explicitly.
/// It is also possible to give previously allocated memory to mimalloc to manage.
/// Heaps can be associated with a specific arena to only allocate memory from that arena.
///
/// \{

/// Each arena has an associated identifier.
typedef int mi_arena_id_t;

/// Reserve OS memory for use by mimalloc. Reserved areas are used
/// before allocating from the OS again. By reserving a large area upfront,
/// allocation can be more efficient, and can be better managed on systems
/// without `mmap`/`VirtualAlloc` (like WASM for example).
/// @param size        The size to reserve.
/// @param commit      Commit the memory upfront.
/// @param allow_large Allow large OS pages (2MiB) to be used?
/// @return \a 0 if successful, and an error code otherwise (e.g. `ENOMEM`).
int  mi_reserve_os_memory(size_t size, bool commit, bool allow_large);

/// @brief Reserve OS memory to be managed in an arena.
/// @param size Size the reserve.
/// @param commit Should the memory be initially committed?
/// @param allow_large Allow the use of large OS pages?
/// @param exclusive  Is the returned arena exclusive?
/// @param arena_id The new arena identifier.
/// @return Zero on success, an error code otherwise.
int mi_reserve_os_memory_ex(size_t size, bool commit, bool allow_large, bool exclusive, mi_arena_id_t* arena_id);

/// Reserve \a pages of huge OS pages (1GiB) evenly divided over \a numa_nodes nodes,
/// but stops after at most `timeout_msecs` seconds.
/// @param pages The number of 1GiB pages to reserve.
/// @param numa_nodes The number of nodes do evenly divide the pages over, or 0 for using the actual number of NUMA nodes.
/// @param timeout_msecs Maximum number of milli-seconds to try reserving, or 0 for no timeout.
/// @returns 0 if successful, \a ENOMEM if running out of memory, or \a ETIMEDOUT if timed out.
///
/// The reserved memory is used by mimalloc to satisfy allocations.
/// May quit before \a timeout_msecs are expired if it estimates it will take more than
/// 1.5 times \a timeout_msecs. The time limit is needed because on some operating systems
/// it can take a long time to reserve contiguous memory if the physical memory is
/// fragmented.
int mi_reserve_huge_os_pages_interleave(size_t pages, size_t numa_nodes, size_t timeout_msecs);

/// Reserve \a pages of huge OS pages (1GiB) at a specific \a numa_node,
/// but stops after at most `timeout_msecs` seconds.
/// @param pages The number of 1GiB pages to reserve.
/// @param numa_node The NUMA node where the memory is reserved (start at 0). Use -1 for no affinity.
/// @param timeout_msecs Maximum number of milli-seconds to try reserving, or 0 for no timeout.
/// @returns 0 if successful, \a ENOMEM if running out of memory, or \a ETIMEDOUT if timed out.
///
/// The reserved memory is used by mimalloc to satisfy allocations.
/// May quit before \a timeout_msecs are expired if it estimates it will take more than
/// 1.5 times \a timeout_msecs. The time limit is needed because on some operating systems
/// it can take a long time to reserve contiguous memory if the physical memory is
/// fragmented.
int mi_reserve_huge_os_pages_at(size_t pages, int numa_node, size_t timeout_msecs);

/// @deprecated Use mi_reserve_huge_os_pages_interleave() or mi_reserve_huge_os_pages_at().
/// Reserve \a pages of 1 GiB memory with a time limit in seconds.
/// Optional \a pages_reserved is set to \a pages on success, or 0 on failure.
/// @return 0 on success, or an error code.
int mi_reserve_huge_os_pages(size_t pages, double max_secs, size_t* pages_reserved);

/// @brief Reserve huge OS pages (1GiB) into a single arena.
/// @param pages             Number of 1GiB pages to reserve.
/// @param numa_node         The associated NUMA node, or -1 for no NUMA preference.
/// @param timeout_msecs     Max amount of milli-seconds this operation is allowed to take. (0 is infinite)
/// @param exclusive         If exclusive, only a heap associated with this arena can allocate in it.
/// @param arena_id          The arena identifier.
/// @return 0 if successful, \a ENOMEM if running out of memory, or \a ETIMEDOUT if timed out.
int   mi_reserve_huge_os_pages_at_ex(size_t pages, int numa_node, size_t timeout_msecs, bool exclusive, mi_arena_id_t* arena_id);

/// @brief Return the minimal alignment required for managed OS memory.
/// @see mi_manage_os_memory(), mi_manage_os_memory_ex()
size_t mi_arena_min_alignment(void);

/// __v3__: Return the minimum arena size in bytes.
/// Extra space may be needed if externally supplied memory must be aligned.
size_t mi_arena_min_size(void);

/// __v3__: Return the current maximum object size allowed in an arena, in bytes.
/// Reflects the `arena_max_object_size` option, clamped to supported limits.
size_t mi_arena_max_object_size(void);

/// Manage a particular memory area for use by mimalloc.
/// This is just like `mi_reserve_os_memory` except that the area should already be
/// allocated in some manner and available for use my mimalloc.
/// @param start       Start of the memory area
/// @param size        The size of the memory area.
/// @param is_committed Is the area already committed?
/// @param is_large    Does it consist of large OS pages? Set this to \a true as well for memory
///                    that should not be decommitted or protected (like rdma etc.)
/// @param is_zero     Does the area consists of zero's?
/// @param numa_node   Possible associated numa node or `-1`.
/// @return \a true if successful, and \a false on error.
bool mi_manage_os_memory(void* start, size_t size, bool is_committed, bool is_large, bool is_zero, int numa_node);

/// @brief Manage externally allocated memory as a mimalloc arena. This memory will not be freed by mimalloc.
/// @param start Start address of the area.
/// @param size  Size in bytes of the area.
/// @param is_committed  Is the memory already committed?
/// @param is_large      Does it consist of (pinned) large OS pages?
/// @param is_zero       Is the memory zero-initialized?
/// @param numa_node     Associated NUMA node, or -1 to have no NUMA preference.
/// @param exclusive     Is the arena exclusive (where only heaps associated with the arena can allocate in it)
/// @param arena_id      The new arena identifier.
/// @return `true` if successful.
bool  mi_manage_os_memory_ex(void* start, size_t size, bool is_committed, bool is_large, bool is_zero, int numa_node, bool exclusive, mi_arena_id_t* arena_id);

/// **experimental**: Callback for committing or decommitting a managed memory range.
/// With \a commit true, return whether committing succeeded and, if \a is_zero is non-NULL,
/// report whether the memory is zero-initialized. With \a commit false, return whether
/// the range was decommitted and must be recommitted before reuse.
/// Calls may be concurrent. \a user_arg is the argument passed to mi_manage_memory().
typedef bool (mi_commit_fun_t)(bool commit, void* start, size_t size, bool* is_zero, void* user_arg);

/// __v3__, **experimental**: As mi_manage_os_memory_ex(), with a custom commit/decommit callback.
/// Pass \a NULL for \a commit_fun to use the OS primitives. The memory and callback argument
/// must remain valid while the arena is used; mimalloc does not free externally supplied memory.
/// Pinned memory cannot be decommitted or protected and is rejected in secure builds on platforms with guard pages.
/// @return \a true on success; optional \a arena_id receives the arena identifier.
bool mi_manage_memory(void* start, size_t size, bool is_committed, bool is_pinned, bool is_zero, int numa_node, bool exclusive,
                      mi_commit_fun_t* commit_fun, void* commit_fun_arg, mi_arena_id_t* arena_id);


/// @brief Show all current arena's.
/// This is a debugging aid that reads the page metadata of all threads without synchronization:
/// the output may be inconsistent if other threads use mimalloc concurrently.
void mi_debug_show_arenas(void);

/// __v3__: Print the current subprocess's arenas; equivalent to mi_debug_show_arenas()
/// (with the same caveat).
void mi_arenas_print(void);

/// __v3__: Try to purge unused memory in the main subprocess's arenas.
/// Does not purge if purging is disabled by the runtime options.
void mi_arenas_purge(void);

/// @brief  Return the start and size of an arena.
/// @param arena_id  The arena identifier.
/// @param size      Returned size in bytes of the (virtual) arena area.
/// @return base address of the arena (on CHERI this pointer has zero-length bounds and cannot be dereferenced).
void* mi_arena_area(mi_arena_id_t arena_id, size_t* size);

/// __v3__: Test whether \a p is inside the arena or one of its subarenas.
/// This checks address ranges, not whether \a p is a live allocation.
bool mi_arena_contains(mi_arena_id_t arena_id, const void* p);

/// @brief Create a new heap that only allocates in the specified arena.
/// @param arena_id The arena identifier.
/// @return The new heap or `NULL`.
mi_heap_t* mi_heap_new_in_arena(mi_arena_id_t arena_id);

/// @brief __v1__,__v2__: Create a new heap.
/// @param heap_tag       The heap tag associated with this heap; heaps only reclaim memory between heaps with the same tag.
/// @param allow_destroy  Is \a mi_heap_destroy allowed?  Not allowing this allows the heap to reclaim memory from terminated threads.
/// @param arena_id       If not 0, the heap will only allocate from the specified arena.
/// @return A new heap or `NULL` on failure.
///
/// The \a arena_id can be used by runtimes to allocate only in a specified pre-reserved arena.
/// This is used for example for a compressed pointer heap in Koka.
/// The \a heap_tag enables heaps to keep objects of a certain type isolated to heaps with that tag.
/// This is used for example in the CPython integration.
/// @see mi_heap_new_in_arena() for __v3__
mi_heap_t* mi_heap_new_ex(int heap_tag, bool allow_destroy, mi_arena_id_t arena_id);

/// \}


/// \defgroup subproc Subprocesses
/// A sub-process contains its own arena's and heaps that are fully separate from the main (sub) process.
///
/// A thread can belong to only one subprocess at a time.
/// This can be used to separate out logically separate parts
/// of a program (like running multiple interpreter instances in CPython).
///
/// \{

/// A process can associate threads with sub-processes.
/// Sub-processes are isolated and will not reclaim or visit memory
/// from other sub-processes.
/// Each subprocess always has an associated main heap.
typedef void* mi_subproc_id_t;

/// @brief Get the main sub-process identifier.
mi_subproc_id_t mi_subproc_main(void);

/// @brief Get the current sub-process identifier of this thread.
mi_subproc_id_t mi_subproc_current(void);

/// @brief Create a fresh sub-process (with no associated threads yet).
/// @return The new sub-process identifier.
mi_subproc_id_t mi_subproc_new(void);

/// @brief __v3__: Destroy a previously created sub-process.
/// @param subproc The sub-process identifier.
/// Only destroy sub-processes if all associated threads have terminated.
void mi_subproc_destroy(mi_subproc_id_t subproc);

/// @brief __v1__,__v2__: Delete a previously created sub-process.
/// @param subproc The sub-process identifier.
/// Only delete sub-processes if all associated threads have terminated.
/// @see mi_subproc_destroy()
void mi_subproc_delete(mi_subproc_id_t subproc);

/// @brief Add the current thread to the given sub-process.
/// This should be called right after a thread is created
/// (and no allocation has taken place yet).
void mi_subproc_add_current_thread(mi_subproc_id_t subproc);

/// @brief The type of a heap visitor function.
/// @return Return `true` to keep visiting. Returning `false` will
/// stop visiting further heaps.
typedef bool (mi_heap_visit_fun)(mi_heap_t* heap, void* arg);

/// @brief Visit all heaps belonging to a subprocess.
/// @param subproc The subprocess that the heaps should belong to
/// @param visitor The visitor function is called with each heap in `subproc`
/// @param arg A user argument that is passed to each visitor function call.
/// Return `true` if all heaps are visited (and false otherwise).
/// The visitor may create or delete heaps; heaps created during the visit may or may not be visited.
bool mi_subproc_visit_heaps(mi_subproc_id_t subproc, mi_heap_visit_fun* visitor, void* arg);

/// \}


// ------------------------------------------------------
// Extended functionality
// ------------------------------------------------------

/// \defgroup extended Extended Functions
/// Internal functionality.
///
/// \{

/// @brief Return the mimalloc version.
/// @return The version. For v1,v2 the version is 100*major + 10*minor + patch (for example 227 for v2.2.7).
/// For __v3__, it is 1000*major + 100*minor + path (for example, 3207 for v3.2.7).
int  mi_version(void);

/// Eagerly free memory.
/// @param force If \a true, aggressively return memory to the OS (can be expensive!)
///
/// Regular code should not have to call this function. It can be beneficial
/// in very narrow circumstances; in particular, when a long running thread
/// allocates a lot of blocks that are freed by other threads it may improve
/// resource usage by calling this every once in a while.
void mi_collect(bool force);

/// @deprecated Historical collection API, declared but not implemented in __v3__.
/// Use mi_collect() instead.
void mi_collect_reduce(size_t target_thread_owned);

/// Initialize mimalloc for the process. Normally called automatically; repeated calls have no effect.
void mi_process_init(void);

/// Perform process-exit cleanup. Normally called automatically on process exit or library unload.
/// Not intended for use while the program continues allocating.
void mi_process_done(void);

/// __v3__: Communicate that a thread is in a threadpool.
/// This is done automatically for threads in the Windows threadpool,
/// but if using a custom threadpool it is good to call this on worker threads.
/// Internally, mimalloc uses different locality heuristics for worker threads
/// to try to reduce non-local accesses.
void mi_thread_set_in_threadpool(void);

/// Is the C runtime \a malloc API redirected?
/// @returns \a true if all malloc API calls are redirected to mimalloc.
///
/// Currently only used on Windows.
bool mi_is_redirected();

/// Initialize mimalloc on a thread.
/// Should not be used as on most systems (pthreads, windows) this is done
/// automatically.
void mi_thread_init(void);

/// Uninitialize mimalloc on a thread.
/// Should not be used as on most systems (pthreads, windows) this is done
/// automatically. Ensures that any memory that is not freed yet (but will
/// be freed by other threads in the future) is properly handled.
/// Afterwards, the thread is not implicitly re-initialized: allocations
/// (for example in thread-local destructors) use a shared fallback heap
/// until mi_thread_init() is called explicitly.
/// Cannot be called from within a deferred free, output, or error function, or from
/// within a mi_heap_visit_blocks() visitor (in which case an \a EINVAL error is raised).
void mi_thread_done(void);

/// Type of deferred free functions.
/// @param force If \a true all outstanding items should be freed.
/// @param heartbeat A monotonically increasing count.
/// @param arg Argument that was passed at registration to hold extra state.
///
/// @see mi_register_deferred_free
typedef void (mi_deferred_free_fun)(bool force, unsigned long long heartbeat, void* arg);

/// Register a deferred free function.
/// @param deferred_free Address of a deferred free-ing function or \a NULL to unregister.
/// @param arg Argument that will be passed on to the deferred free function.
///
/// Some runtime systems use deferred free-ing, for example when using
/// reference counting to limit the worst case free time.
/// Such systems can register (re-entrant) deferred free function
/// to free more memory on demand. When the \a force parameter is
/// \a true all possible memory should be freed.
/// The per-thread \a heartbeat parameter is monotonically increasing
/// and guaranteed to be deterministic if the program allocates
/// deterministically. The \a deferred_free function is guaranteed
/// to be called deterministically after some number of allocations
/// (regardless of freeing or available free memory).
/// At most one \a deferred_free function can be active.
/// The function is always called with the argument it was registered with, but after
/// re-registration other threads may still call the previous function for a short while.
///
/// The deferred free, output, and error functions can allocate and free, but nested callbacks are
/// limited (to 8) and exceeding this is a fatal error. These functions cannot call mi_thread_done(),
/// or delete, destroy, or release a heap or theap in use by the current thread (in which case an \a EINVAL
/// error is raised), as the operation that invoked the callback may still be using it.
void   mi_register_deferred_free(mi_deferred_free_fun* deferred_free, void* arg);

/// Type of output functions.
/// @param msg Message to output.
/// @param arg Argument that was passed at registration to hold extra state.
///
/// @see mi_register_output()
typedef void (mi_output_fun)(const char* msg, void* arg);

/// Register an output function.
/// @param out The output function, use `NULL` to output to stderr.
/// @param arg Argument that will be passed on to the output function.
///
/// The `out` function is called to output any information from mimalloc,
/// like verbose or warning messages.
/// The function is always called with the argument it was registered with, but after
/// re-registration other threads may still call the previous function for a short while.
/// See mi_register_deferred_free() for the restrictions on callbacks.
void mi_register_output(mi_output_fun* out, void* arg);

/// Type of error callback functions.
/// @param err Error code (see mi_register_error() for a complete list).
/// @param arg Argument that was passed at registration to hold extra state.
///
/// @see mi_register_error()
typedef void (mi_error_fun)(int err, void* arg);

/// Register an error callback function.
/// @param errfun The error function that is called on an error (use \a NULL for default)
/// @param arg Extra argument that will be passed on to the error function.
///
/// The \a errfun function is called on an error in mimalloc after emitting
/// an error message (through the output function). It as always legal to just
/// return from the \a errfun function in which case allocation functions generally
/// return \a NULL or ignore the condition. An \a EFAULT error message is always shown,
/// and when compiled in secure mode, mimalloc always calls abort() after an \a EFAULT error
/// (even if the error function returns). The possible error
/// codes are:
/// * \a EAGAIN: Double free was detected (only in debug and secure mode).
/// * \a EFAULT: Corrupted free list or meta-data was detected (only in debug and secure mode).
/// * \a ENOMEM: Not enough memory available to satisfy the request.
/// * \a EOVERFLOW: Too large a request, for example in mi_calloc(), the \a count and \a size parameters are too large.
/// * \a EINVAL: Trying to free or re-allocate an invalid pointer.
///
/// Independent of the error code passed to \a errfun, allocation functions that return \a NULL
/// set \a errno as required by POSIX: \a ENOMEM, or \a EINVAL for an invalid alignment.
/// Other errors (like freeing an invalid pointer) do not modify \a errno.
///
/// The function is always called with the argument it was registered with, but after
/// re-registration other threads may still call the previous function for a short while.
/// See mi_register_deferred_free() for the restrictions on callbacks.
void mi_register_error(mi_error_fun* errfun, void* arg);

/// \}





// ------------------------------------------------------
// Statistics
// ------------------------------------------------------

/// \defgroup stats Statistics
/// Print out allocation statistics.
/// \{

/// Statistics version. Increased on each backward incompatible change.
#define MI_STAT_VERSION   4

/// Helper to declare a properly initialized mi_stats_t() local variable as \a name
/// where the \a size and \a version fields are properly initialized.
/// For example:
/// ```
/// mi_stats_t_decl(stats);
/// if (mi_stats_get(&stats)) {
///   ...
/// }
/// ```
#define mi_stats_t_decl(name)

/// Statistics. See [include/mimalloc-stats.h](https://github.com/microsoft/mimalloc/blob/main/include/mimalloc-stats.h) for the full definition.
struct mi_stats_s {
  /// initialize with `sizeof(mi_stats_t)` (so linking dynamically with a separately compiled mimalloc is safe)
  size_t size;
  /// initialize with `MI_STAT_VERSION (so linking dynamically with a separately compiled mimalloc is safe)
  size_t version;
};

/// Statistics. See [include/mimalloc-stats.h](https://github.com/microsoft/mimalloc/blob/main/include/mimalloc-stats.h) for the full definition.
typedef struct mi_stats_s mi_stats_t;

/// Initialize only the size and version fields of \a stats, leaving counters unchanged.
void mi_stats_header_init(mi_stats_t* stats);

/// Zero all counters and initialize the size and version fields of \a stats.
/// @see mi_stats_t_decl()
void mi_stats_init(mi_stats_t* stats);


/// @brief Print out all process info.
/// @see mi_process_info()
void mi_process_info_print(void);

/// @brief Print out all process info.
/// @param out An output function or \a NULL for the default.
/// @param arg Optional argument passed to \a out (if not \a NULL)
/// @see mi_process_print()
void mi_process_info_print_out(mi_output_fun* out, void* arg);

/// Return process information (time and memory usage).
/// @param elapsed_msecs   Optional. Elapsed wall-clock time of the process in milli-seconds.
/// @param user_msecs      Optional. User time in milli-seconds (as the sum over all threads).
/// @param system_msecs    Optional. System time in milli-seconds.
/// @param current_rss     Optional. Current resident set size (working set).
/// @param peak_rss        Optional. Peak resident set size (working set).
/// @param current_commit  Optional. Current memory charged to the process (footprint).
/// @param peak_commit     Optional. Peak memory charged to the process (footprint).
/// @param page_faults     Optional. Count of hard page faults.
///
/// The resident set size (rss) is the memory that is currently in physical memory, including shared pages
/// and pages that are freed but not yet reclaimed by the OS. The \a commit is the memory charged to the process
/// (its footprint), including private memory that is swapped out or compressed.
/// The \a current_rss is precise on Windows, macOS, and Linux; other systems estimate this using \a current_commit.
/// The \a commit is precise on Windows (the commit charge) and macOS (the physical footprint), but estimated
/// on other systems as the amount of read/write accessible memory reserved by mimalloc.
void mi_process_info(size_t* elapsed_msecs, size_t* user_msecs, size_t* system_msecs, size_t* current_rss, size_t* peak_rss, size_t* current_commit, size_t* peak_commit, size_t* page_faults);


/// @deprecated Use mi_stats_print_out() with \a NULL for the default output.
/// @param out Ignored, outputs to the registered output function or stderr by default.
///
/// Most detailed when using a debug build.
void mi_stats_print(void* out);

/// Print statistics of the current subprocess aggregated over all its heaps.
/// @param out An output function or \a NULL for the default.
/// @param arg Optional argument passed to \a out (if not \a NULL)
///
/// Most detailed when using a debug build.
void mi_stats_print_out(mi_output_fun* out, void* arg);

/// @deprecated Print the current default theap's statistics, then merge them into its parent heap.
/// \a out may be \a NULL for the default output. Prefer mi_heap_stats_print_out().
void mi_thread_stats_print_out(mi_output_fun* out, void* arg);

/// @brief Get the statistics for the current subprocess aggregated over all its heaps.
/// @param stats Pointer to a mi_stats_t() structure (declared as `mi_stats_t_decl(name)`).
/// @return \a true if \a stats is not \a NULL, and if \a stats->size
/// and \a stats->version match the `sizeof(mi_stats_t)` and `MI_STAT_VERSION`
/// with the linked mimalloc version.
bool mi_stats_get(mi_stats_t* stats);

/// @brief Get the statistics for the current subprocess aggregated over all its heaps as JSON.
/// @param buf_size Byte size of the buffer \a buf (or 0 if \a buf is \a NULL)
/// @param buf The buffer. Pass \a NULL to allocate a fresh buffer.
/// @return Pointer to the buffer or \a NULL on failure.
/// Use mi_free() to free the buffer if the \a buf parameter was \a NULL.
char*  mi_stats_get_json(size_t buf_size, char* buf);

/// @brief __v3__: Return the block size for the given bin.
size_t  mi_stats_get_bin_size(size_t bin);

/// @brief __v3__: Return statistics for a given heap.
/// @param heap The heap.
/// @param stats Pointer to a mi_stats_t() structure (declared as `mi_stats_t_decl(name)`).
/// @return \a true if \a stats is not \a NULL, and if \a stats->size
/// and \a stats->version match the `sizeof(mi_stats_t)` and `MI_STAT_VERSION`
/// with the linked mimalloc version.
bool mi_heap_stats_get(mi_heap_t* heap, mi_stats_t* stats);

/// @brief __v3__: Get the statistics for a heap as JSON.
/// @param heap The heap.
/// @param buf_size Byte size of the buffer \a buf (or 0 if \a buf is \a NULL).
/// @param buf The buffer. Pass \a NULL to allocate a fresh buffer.
/// @return Pointer to the buffer or \a NULL on failure.
/// Use mi_free() to free the buffer if the \a buf parameter was \a NULL.
char* mi_heap_stats_get_json(mi_heap_t* heap, size_t buf_size, char* buf);      // use mi_free to free the result if the input buf == NULL

/// @brief __v3__: Show the heap statistics as JSON.
/// @param heap The heap.
/// @param out An output function or \a NULL for the default.
/// @param arg Optional argument passed to \a out (if not \a NULL)
void mi_heap_stats_print_out(mi_heap_t* heap, mi_output_fun* out, void* arg);

/// @brief __v3__: xplicitly merge the statistics of the current heap with the subprocess.
/// @param heap The heap.
/// After this call, the heap statistics are reset.
void mi_heap_stats_merge_to_subproc(mi_heap_t* heap);

/// @brief __v3__: Get statistics for a given subprocess aggregated over all its heaps.
/// @param subproc_id The subprocess
/// @param stats Pointer to a mi_stats_t() structure (declared as `mi_stats_t_decl(name)`).
/// @return \a true if \a stats is not \a NULL, and if \a stats->size
/// and \a stats->version match the `sizeof(mi_stats_t)` and `MI_STAT_VERSION`
/// with the linked mimalloc version.
bool mi_subproc_stats_get(mi_subproc_id_t subproc_id, mi_stats_t* stats);

/// __v3__: Get subprocess statistics without aggregating its heaps.
/// Initialize \a stats with mi_stats_init() or mi_stats_t_decl() first.
/// @return \a false for an invalid subprocess or incompatible statistics size/version.
bool mi_subproc_stats_get_exclusive(mi_subproc_id_t subproc_id, mi_stats_t* stats);

/// __v3__: Get statistics for a theap belonging to the calling thread.
/// Initialize \a stats with mi_stats_init() or mi_stats_t_decl() first.
/// @return \a false if the statistics cannot be copied or their size/version is incompatible.
bool mi_theap_stats_get(mi_theap_t* theap, mi_stats_t* stats);

/// __v3__: Merge a theap's statistics into its parent heap and clear the theap counters.
/// The theap must belong to the calling thread.
void mi_theap_stats_merge_to_heap(mi_theap_t* theap);

/// @brief __v3__: Show the subproc statistics aggregated over all its heaps as JSON.
/// @param subproc_id The subprocess.
/// @param buf_size Byte size of the buffer \a buf (or 0 if \a buf is \a NULL).
/// @param buf The buffer. Pass \a NULL to allocate a fresh buffer.
/// @return Pointer to the buffer or \a NULL on failure.
/// Use mi_free() to free the buffer if the \a buf parameter was \a NULL.
char* mi_subproc_stats_get_json(mi_subproc_id_t subproc_id, size_t buf_size, char* buf);      // use mi_free to free the result if the input buf == NULL

/// @brief __v3__: Print the subproc statistics aggregated over all its heaps.
/// @param subproc_id The subprocess.
/// @param out An output function or \a NULL for the default.
/// @param arg Optional argument passed to \a out (if not \a NULL)
void  mi_subproc_stats_print_out(mi_subproc_id_t subproc_id, mi_output_fun* out, void* arg);


/// @brief __v3__: Print statistics for a given subprocess with each heap separately printed.
/// @param subproc_id The subprocess
/// @param out An output function or \a NULL for the default.
/// @param arg Optional argument passed to \a out (if not \a NULL)
void mi_subproc_heap_stats_print_out(mi_subproc_id_t subproc_id, mi_output_fun* out, void* arg);

/// @brief __v3__: Show the given statistics as JSON.
/// @param stats The statistics.
/// @param buf_size Byte size of the buffer \a buf (or 0 if \a buf is \a NULL).
/// @param buf The buffer. Pass \a NULL to allocate a fresh buffer.
/// @return Pointer to the buffer or \a NULL on failure.
/// Use mi_free() to free the buffer if the \a buf parameter was \a NULL.
char*  mi_stats_as_json( mi_stats_t* stats, size_t buf_size, char* buf);

/// __v1__,__v2__: Reset statistics.
/// @deprecated In __v3__, use the \ref stats "heap and subprocess statistics APIs".
void mi_stats_reset(void);

/// __v1__,__v2__: Merge thread local statistics with the main statistics and reset.
/// @deprecated In __v3__, use the \ref stats "heap and subprocess statistics APIs".
void mi_stats_merge(void);

/// \}

// ------------------------------------------------------
// Heap Profiling
// ------------------------------------------------------

/// \defgroup profiling Heap Profiling
/// __v3__: Sample allocations using the built-in pprof-compatible profiler or custom profiling hooks.
///
/// Include `<mimalloc-profile.h>` and build with profiling support (`-DMI_PROFILE=ON`).
/// The profiling API is **experimental** and may still change.
///
/// **Programmatic profiling**
///
/// Explicit profiler APIs remain available in secure builds and when environment-based
/// activation is disabled. Create a profiler, attach it, and then start sampling:
///
/// ```c
/// #include <mimalloc.h>
/// #include <mimalloc-profile.h>
///
/// int main(void) {
///   mi_profiler_t* prof = mi_pprof_profiler_new(
///       512 * 1024,    // sample roughly every 512 KiB
///       "myprofile",   // output basename; protobuf format
///       0, 0, 0);      // no automatic snapshots
///   if (prof == NULL) return 1;
///
///   if (!mi_profile(prof)) {
///     mi_pprof_profiler_delete(prof);
///     return 1;
///   }
///   mi_profiler_start(prof);
///
///   // Run your workload here; join worker threads before cleanup.
///
///   mi_profiler_stop(prof);
///   mi_profiler_snapshot(prof);
///   mi_profile_detach(prof);          // detach before deleting
///   mi_pprof_profiler_delete(prof);
///   return 0;
/// }
/// ```
///
/// Stopping sampling does not detach the profiler: its `on_free` callback can still
/// be invoked for sampled allocations. Before deleting a profiler, detach it from
/// all associated heaps and subprocesses, and ensure no other thread can still
/// invoke its callbacks.
///
/// **Page accounting**
///
/// A profiler with an `on_page` callback is notified whenever a page is acquired for,
/// or released from, a heap it is attached to, even while sampling is stopped. This can
/// be used to track or limit the memory of a heap. This has little overhead.
/// A fresh page is first reserved (`MI_ON_PAGE_RESERVE` with a `NULL` page and the requested size)
/// before it is allocated, and then acquired (`MI_ON_PAGE_ACQUIRE` with the page and its full size);
/// a release (`MI_ON_PAGE_RELEASE`) passes the same page and size as its acquisition. To balance,
/// only count acquisitions and releases and ignore reservations.
/// Returning `false` for a reservation or acquisition vetoes the page, and the allocation fails like
/// out-of-memory; other page profilers that acquired the page are released again. The
/// return value is ignored for releases and for pages that move to another heap
/// (as on mi_heap_delete()). Attach a page profiler with mi_heap_profile() before the
/// heap allocates, and keep it attached until the heap is deleted or destroyed;
/// otherwise acquisitions and releases do not balance. All releases are reported before
/// mi_heap_delete() or mi_heap_destroy() returns. The `on_page` callback must not allocate
/// from or free to the profiled heap on the calling thread (as it can be called during internal
/// page queue traversals); using other heaps is fine. Note: when profiling mi_heap_main() this
/// includes `malloc` and `free`.
///
/// **Environment-based profiling**
///
/// When both `MI_SECURE=0` and `MI_SECURE_ENV=0`, `MIMALLOC_PROFILE=<basename>`
/// activates the built-in profiler for the main subprocess. Elevated processes
/// ignore this environment variable regardless of build settings.
///
/// - `MIMALLOC_PROFILE_SAMPLE_RATE`: approximate number of allocated bytes between samples
///   (default: `512KiB`).
/// - `MIMALLOC_PROFILE_ALLOC_INTERVAL`: allocated bytes between automatic snapshots
///   (default: `1GiB`; `0` disables).
/// - `MIMALLOC_PROFILE_INUSE_INTERVAL`: growth in in-use bytes between automatic snapshots
///   (default: `0`, disabled).
/// - `MIMALLOC_PROFILE_TIME_INTERVAL`: seconds between automatic snapshots, checked
///   on allocation events (default: `0`, disabled).
///
/// Snapshots use protobuf format by default. A basename ending in `.heap` or `.text`
/// selects the text heap-profile format instead.
///
/// \{

/// Profiler type. Custom profiler fields and callback types are defined in `<mimalloc-profile.h>`.
typedef struct mi_profiler_s mi_profiler_t;

/// @brief **experimental**: Create the built-in pprof-compatible profiler.
/// @param initial_threshold Approximate number of allocated bytes between samples (for example, `512 * 1024`).
/// @param base_file_name Output basename. A `.heap` or `.text` extension selects text format;
/// any other extension, or none, selects protobuf format. A filename extension is stripped.
/// @param alloc_interval_size Allocated bytes between automatic snapshots, or `0` to disable.
/// @param inuse_interval_size Growth in in-use bytes between automatic snapshots, or `0` to disable.
/// @param time_interval_secs Seconds between automatic snapshots, or `0` to disable.
/// Time intervals are checked on allocation events, not by a background timer.
/// @return A profiler, or \a NULL on failure.
/// The returned profiler must be attached and started before it samples allocations.
/// @see mi_profile(), mi_profiler_start(), mi_pprof_profiler_delete()
mi_profiler_t* mi_pprof_profiler_new(size_t initial_threshold, const char* base_file_name, size_t alloc_interval_size, size_t inuse_interval_size, size_t time_interval_secs);

/// **experimental**: Delete a built-in profiler created by mi_pprof_profiler_new().
/// First detach the profiler and ensure no other thread can still invoke its callbacks.
/// Deleting a profiler does not take a final snapshot; use mi_profiler_snapshot() explicitly.
/// Other profilers are not deleted (and a warning is emitted).
void mi_pprof_profiler_delete(mi_profiler_t* profiler);

/// **experimental**: Create a new USDT profiler (on Linux x64 and arm64).
/// It fires the `mimalloc:sample_alloc(ptr,size,weight)` and `mimalloc:sample_free(ptr,size,weight)`
/// USDT probes on sampled allocations. Sampling starts automatically when a tracer attaches
/// to one of the probes (and stops when it detaches), except in secure mode or elevated processes.
/// Calling this function disables automatic activation (ending an automatically started session) such that
/// the profiler can be attached to the process (or a specific heap using mi_heap_profile()) and started explicitly:
/// ```c
/// #include <mimalloc.h>
/// #include <mimalloc-profile.h>
///
/// int main(void) {
///   mi_profiler_t* prof = mi_usdt_profiler_new(0);  // 0: use `MIMALLOC_PROFILE_SAMPLE_RATE` (512 KiB by default)
///   if (prof == NULL) return 1;                     // USDT probes are not supported
///   if (!mi_profile(prof)) {                        // fails if no more profilers can be attached
///     mi_usdt_profiler_delete(prof);
///     return 1;
///   }
///   mi_profiler_start(prof);
///
///   // Run your workload here; join worker threads before cleanup.
///
///   mi_profiler_stop(prof);
///   mi_profile_detach(prof);                        // detach before deleting
///   mi_usdt_profiler_delete(prof);
///   return 0;
/// }
/// ```
/// @param sample_rate The mean sample rate in bytes, or 0 to use the `MIMALLOC_PROFILE_SAMPLE_RATE` option (512 KiB by default).
/// @return The USDT profiler, or \a NULL if USDT probes are not supported (or out of memory).
/// @see \ref profiling_guide
mi_profiler_t* mi_usdt_profiler_new(size_t sample_rate);

/// **experimental**: Delete a USDT profiler.
/// @param profiler The profiler returned by mi_usdt_profiler_new() (or \a NULL).
/// Detach the profiler first (using mi_profile_detach() or mi_heap_profile_detach()),
/// and ensure no other threads are still allocating with it.
/// Other profilers are not deleted (and a warning is emitted).
void mi_usdt_profiler_delete(mi_profiler_t* profiler);

/// **experimental**: Attach a profiler to the current and future heaps of the main subprocess.
/// Heaps excluded by mi_heap_profile_disable() remain excluded.
/// Pass \a NULL to detach all profilers. Attaching stops sampling; use mi_profiler_start() to start it.
/// @return \a true on success; fails if the profiler is already attached, or if no more profilers can be attached.
/// @see mi_heap_profile()
bool mi_profile(mi_profiler_t* profiler);

/// **experimental**: Detach a profiler from the main subprocess and its heaps.
/// @param profiler The profiler to detach, or \a NULL to detach all profilers.
/// @return \a true if the profiler was attached (or if \a profiler is \a NULL).
bool mi_profile_detach(mi_profiler_t* profiler);

/// **experimental**: Attach a profiler to the current and future heaps of a particular subprocess.
/// Heaps excluded by mi_heap_profile_disable() remain excluded.
/// Pass \a NULL as the profiler to detach all profilers. Attaching stops sampling.
/// @return \a true on success; fails if the profiler is already attached, or if no more profilers can be attached.
bool mi_subproc_profile(mi_subproc_id_t subproc_id, mi_profiler_t* profiler);

/// **experimental**: Detach a profiler from a particular subprocess and its heaps.
/// @param subproc_id The subprocess.
/// @param profiler The profiler to detach, or \a NULL to detach all profilers.
/// @return \a true if the profiler was attached (or if \a profiler is \a NULL).
bool mi_subproc_profile_detach(mi_subproc_id_t subproc_id, mi_profiler_t* profiler);

/// **experimental**: Attach a profiler to a particular heap, or pass \a NULL as the profiler to detach all profilers.
/// Multiple profilers (up to 4 by default, see `MI_PROFILERS_MAX`) can be attached at the same time,
/// where each profiler samples at its own rate (and an allocation can be sampled by multiple profilers).
/// Attaching stops sampling. The `on_free` callback is only invoked for allocations
/// sampled by this profiler since it was last attached.
/// @return \a true on success; fails if the profiler is already attached, or if no more profilers can be attached.
bool mi_heap_profile(mi_heap_t* heap, mi_profiler_t* profiler);

/// **experimental**: Detach a profiler from a particular heap.
/// @param heap The heap.
/// @param profiler The profiler to detach, or \a NULL to detach all profilers.
/// @return \a true if the profiler was attached (or if \a profiler is \a NULL).
bool mi_heap_profile_detach(mi_heap_t* heap, mi_profiler_t* profiler);

/// **experimental**: Exclude a heap from profiling, even when a profiler is subsequently attached to its subprocess.
/// Useful for a heap used by a custom profiler to allocate its own metadata.
void mi_heap_profile_disable(mi_heap_t* heap);

/// **experimental**: Start sampling with an attached profiler.
/// @return Whether the profiler was already running; \a false on the first start is normal.
bool mi_profiler_start(mi_profiler_t* profiler);

/// **experimental**: Stop sampling. The `on_free` callback can still run until the profiler is detached.
/// @return Whether the profiler was running before this call.
bool mi_profiler_stop(mi_profiler_t* profiler);

/// **experimental**: Take a snapshot of the current profile.
/// May be called while sampling is stopped. Concurrent calls may skip a snapshot
/// if another snapshot callback is already running.
void mi_profiler_snapshot(mi_profiler_t* profiler);

/// \}

// ------------------------------------------------------
// Runtime Options
// ------------------------------------------------------

/// \defgroup options Runtime Options and Environment Variables
/// Set runtime parameters through both programmatic options and environment variables.
///
/// Besides setting them programmatically with mi_option_set(), all options can also be set
/// through environment variables named `MIMALLOC_<option>`, where `<option>` is the option
/// name without the `mi_option_` prefix in upper case. For example:
/// ```
/// > env MIMALLOC_SHOW_STATS=1 MIMALLOC_ARENA_RESERVE=256MiB ./myprogram
/// ```
/// sets #mi_option_show_stats and #mi_option_arena_reserve. Boolean options accept
/// `1`, `true`, `yes`, or `on` (and `0`, `false`, `no`, or `off`), and size options accept
/// an optional `K`, `M`, `G`, or `T` multiplier (powers of 1024), optionally followed by `i`,
/// and an optional `B` (like `256MiB`, `256M`, or `4096B`).
/// Most environment options are ignored in elevated processes (like a `setuid` executable),
/// and in secure builds some options that weaken security are ignored as well.
///
/// When mimalloc is built with `cmake -DMI_ENV_PREFIX=<PREFIX>`, the environment
/// variables are named `<PREFIX>_MIMALLOC_<option>` instead (and plain `MIMALLOC_<option>`
/// variables are ignored). For example, with `-DMI_ENV_PREFIX=MYAPP` the statistics are shown with
/// `MYAPP_MIMALLOC_SHOW_STATS=1`. This is useful to isolate the options when multiple instances
/// of mimalloc are loaded in the same process. The prefix must be an identifier of at most 16 characters.
///
/// \{

/// @brief Print out all runtime parameters for mimalloc.
/// Also printed with `MIMALLOC_VERBOSE=1` at startup.
void mi_options_print(void);

/// @brief Print out all process info.
/// @param out An output function or \a NULL for the default.
/// @param arg Optional argument passed to \a out (if not \a NULL)
/// Also printed with `MIMALLOC_VERBOSE=1` at startup.
/// @see mi_options_print()
void mi_options_print_out(mi_output_fun* out, void* arg);


/// Runtime options.
///
/// Options prefixed with `mi_option_deprecated_...` have been
/// removed from mimalloc and no longer have any effect.
typedef enum mi_option_e {
  // stable options
  mi_option_show_errors,  ///< Print error messages.
  mi_option_show_stats,   ///< Print statistics on termination.
  mi_option_verbose,      ///< Print verbose messages.
  mi_option_max_errors,                 ///< issue at most N error messages
  mi_option_max_warnings,               ///< issue at most N warning messages

  // advanced options
  mi_option_reserve_huge_os_pages,    ///< reserve N huge OS pages (1GiB pages) at startup
  mi_option_reserve_huge_os_pages_at, ///< Reserve N huge OS pages at a specific NUMA node N.
  mi_option_reserve_os_memory,        ///< reserve specified amount of OS memory in an arena at startup (internally, this value is in KiB; use mi_option_get_size())
  mi_option_allow_large_os_pages,     ///< allow large (2 or 4 MiB) OS pages, implies eager commit.
  mi_option_purge_decommits,          ///< should a memory purge decommit? (=1). Set to 0 to use memory reset on a purge (instead of decommit)
  mi_option_arena_reserve,            ///< initial memory size for arena reservation (= 1 GiB on 64-bit) (internally, this value is in KiB; use mi_option_get_size())
  mi_option_os_tag,                   ///< tag used for OS logging (macOS only for now) (=100)
  mi_option_retry_on_oom,             ///< retry on out-of-memory for N milli seconds (=400), set to 0 to disable retries. (only on windows)
  mi_option_generic_collect,          ///< collect heaps every N (=10000) generic allocation calls
  mi_option_allow_thp,                ///< Transparent huge pages: 0 disable for the process, 1 allow, 2 allow and avoid splitting on purge. Default: 2 on Linux, 0 on Android; an explicit mi_option_minimal_purge_size overrides the purge behavior.

  // guard pages
  mi_option_guarded_min,              ///< only used when building with MI_GUARDED: minimal rounded object size for guarded objects (=0)
  mi_option_guarded_max,              ///< only used when building with MI_GUARDED: maximal rounded object size for guarded objects (=0)
  mi_option_unsafe_guarded_precise,   ///< disregard minimal alignment requirement to always place guarded blocks exactly in front of a guard page (=0)
  mi_option_guarded_sample_rate,      ///< guard an object in the min/max range about every N requested bytes (=0)
  mi_option_guarded_sample_seed,      ///< can be set to allow for a (more) deterministic re-execution when a guard page is triggered (=0)

  // experimental options
  mi_option_eager_commit,             ///< __v1__,__v2__: eager commit segments? (after `eager_commit_delay` segments) (enabled by default).
  mi_option_eager_commit_delay,       ///< __v2__: the first N segments per thread are not eagerly committed (but per page in the segment on demand)
  mi_option_arena_eager_commit,       ///< eager commit arenas? Use 2 to enable just on overcommit systems (=2)
  mi_option_abandoned_page_purge,     ///< __v1__,__v2__: immediately purge delayed purges on thread termination
  mi_option_purge_delay,              ///< memory purging is delayed by N milli seconds; use 0 for immediate purging or -1 for no purging at all. (=10)
  mi_option_use_numa_nodes,           ///< 0 = use all available numa nodes, otherwise use at most N nodes.
  mi_option_disallow_os_alloc,        ///< 1 = do not use OS memory for allocation (but only programmatically reserved arenas)
  mi_option_max_segment_reclaim,        ///< __v2__: max. percentage of the abandoned segments can be reclaimed per try (=10%)
  mi_option_destroy_on_exit,            ///< if set, release all memory on exit; sometimes used for dynamic unloading but can be unsafe
  mi_option_arena_purge_mult,           ///< multiplier for `purge_delay` for the purging delay for arenas (=10)
  mi_option_abandoned_reclaim_on_free,  ///< __v1__,__v2__: allow to reclaim an abandoned segment on a free (=1)
  mi_option_purge_extend_delay,         ///< __v1__,__v2__: extend purge delay on each subsequent delay (=1)
  mi_option_disallow_arena_alloc,       ///< 1 = do not use arena's for allocation (except if using specific arena id's)
  mi_option_visit_abandoned,            ///< __v1__,__v2__: allow visiting heap blocks from abandoned threads (=0)
  mi_option_target_segments_per_thread, ///< __v1__,__v2__: experimental (=0)

  // v3 options
  mi_option_page_reclaim_on_free,       ///< __v3__: reclaim abandoned pages on a free (=0). -1 disallowr always, 0 allows if the page originated from the current theap, 1 allow always
  mi_option_page_full_retain,           ///< __v3__: retain N full (small) pages per size class (=2). Use -1 for infinite (as in __v1__,__v2__).
  mi_option_page_max_candidates,        ///< __v3__: max candidate pages to consider for allocation (=4)
  mi_option_max_vabits,                 ///< __v3__: max user space virtual address bits to consider (=48)
  mi_option_pagemap_commit,             ///< __v3__: commit the full pagemap (to always catch invalid pointer uses) (=0)
  mi_option_page_commit_on_demand,      ///< __v3__: commit page memory on-demand (=0)
  mi_option_page_max_reclaim,           ///< __v3__: don't reclaim pages of the same originating theap if we already own N pages (in that size class) (=-1 (unlimited))
  mi_option_page_cross_thread_max_reclaim, ///< __v3__: don't reclaim pages across threads if we already own N pages (in that size class) (=16)
  mi_option_minimal_purge_size,         ///< __v3__: set minimal purge size (in KiB) (=0). By default set to either 64 or 2048 if THP is enabled. (internal value is in KiB so use mi_option_get_size())
  mi_option_arena_max_object_size,      ///< __v3__: set maximal object size that can be allocated in an arena (in KiB) (=2GiB on 64-bit).

  _mi_option_last
} mi_option_t;


bool  mi_option_is_enabled(mi_option_t option);
void  mi_option_enable(mi_option_t option);
void  mi_option_disable(mi_option_t option);
void  mi_option_set_enabled(mi_option_t option, bool enable);
void  mi_option_set_enabled_default(mi_option_t option, bool enable);

long   mi_option_get(mi_option_t option);
long   mi_option_get_clamp(mi_option_t option, long min, long max);
size_t mi_option_get_size(mi_option_t option);

void  mi_option_set(mi_option_t option, long value);
void  mi_option_set_default(mi_option_t option, long value);

/// \}

// ------------------------------------------------------
// Build Options
// ------------------------------------------------------

/// \defgroup build_options Build Options
/// CMake options and C preprocessor definitions to configure the library at build time.
///
/// CMake options are set at configuration time as `cmake -D<option>=<value>`
/// (use `cmake -LH` to list them with their current value). Most options set a
/// C preprocessor definition that can also be defined directly when building without
/// CMake, for example when compiling the single `src/static.c` file (see \ref build).
/// A `DEFAULT` value is resolved based on the platform and build type.
///
/// | CMake option | C define | Description |
/// |--------------|----------|-------------|
/// | `MI_OVERRIDE` | `MI_MALLOC_OVERRIDE` | Override the standard `malloc` interface (`ON`); see \ref overrides. |
/// | `MI_OVERRIDE_CXX` | `MI_NO_OVERRIDE_CXX` | Also override the C++ `new` and `delete` operators (`ON`); disable if the program defines its own. |
/// | `MI_SECURE` | `MI_SECURE=0..5` | Security mitigations: `OFF` (0), `BASIC` (1), `CHECKED` (2), `ON` (4), or `FULL` (5, guard pages after each mimalloc page). `DEFAULT` is `CHECKED` with `MI_MTE` or `MI_PAC`, level 3 on CHERI, and `OFF` otherwise. See \ref secure_mode. |
/// | `MI_SECURE_ENV` | `MI_SECURE_ENV=0,1` | Only accept the `show_stats`, `verbose`, `show_errors`, and `allow_thp` environment options. `DEFAULT` is `ON` with `MI_SECURE`, `MI_MTE`, or `MI_PAC`. See \ref security_environment. |
/// | `MI_DEBUG` | `MI_DEBUG=0..3` | Assertion checks: `OFF` (0, defines `NDEBUG`), `ON` (1), `INTERNAL` (2, internal invariants), or `FULL` (3, expensive heap invariants). `DEFAULT` is `INTERNAL` in debug builds and `OFF` otherwise. |
/// | `MI_NO_DEBUG` | `NDEBUG` | Disable all assertion checks, even in debug builds. |
/// | `MI_STATS` | `MI_STATS=0..2` | Statistics: `OFF`, `ON`, or `FULL` (also tracks the precise requested bytes). `DEFAULT` is `FULL` in debug builds and `ON` otherwise. See \ref stats. |
/// | `MI_PROFILE` | `MI_PROFILE=0..2` | Sampled heap profiling: `OFF`, `ON`, or `FULL` (fine-grained sampling). `DEFAULT` is `FULL` in debug builds and `ON` otherwise. See \ref profiling. |
/// | `MI_GUARDED` | `MI_GUARDED=0..2` | Support guard pages behind sampled allocations: `OFF`, `ON`, or `FULL` (fine-grained sampling). `DEFAULT` is `FULL` in debug builds and `OFF` otherwise. See \ref guarded. |
/// | `MI_PADDING` | `MI_PADDING=1` | Pad each block to detect heap block overflows. Always enabled in debug builds, with `MI_SECURE=ON`, and with `VALGRIND`, `ASAN`, or `ETW` tracking. |
/// | `MI_NO_PADDING` | `MI_PADDING=0` | Never pad blocks, even in debug builds. |
/// | `MI_FREE_IS_CHECKED` | `MI_FREE_IS_CHECKED=1` | Check for invalid pointers in `mi_free`: `OFF`, `ON`, or `SHARED` (only in the shared library with `MI_OVERRIDE`). Implied by `MI_SECURE` (`CHECKED` or higher), `MI_MTE`, and `MI_PAC`. |
/// | `MI_TRACK` | `MI_TRACK_<tool>=1` | Track allocations with `VALGRIND`, `ASAN` (address sanitizer), `ETW` (Windows event tracing), or `CUSTOM`, where the application defines `mi_track_malloc_hook(p,reqsize,size,zero)` and `mi_track_free_hook(p,size)`. Adds a small overhead. |
/// | `MI_XMALLOC` | `MI_XMALLOC=1` | Call `abort()` when an allocation fails. |
/// | `MI_SHOW_ERRORS` | `MI_SHOW_ERRORS=1` | Show error and warning messages by default (as in debug builds). |
/// | `MI_ENV_PREFIX` | `MI_ENV_PREFIX="<prefix>"` | Read environment options as `<prefix>_MIMALLOC_<option>`. See \ref options. |
/// | `MI_ALLOW_THP` | `MI_DEFAULT_ALLOW_THP=0..2` | Default for #mi_option_allow_thp on Linux and Android: `OFF`, `ON`, or `FULL`. `DEFAULT` is `FULL` on Linux and `OFF` on Android. |
/// | `MI_NO_THP` | `MI_DEFAULT_ALLOW_THP=0` | Same as `MI_ALLOW_THP=OFF`. |
/// | `MI_SKIP_COLLECT_ON_EXIT` | `MI_SKIP_COLLECT_ON_EXIT=1` | Skip collecting memory on program exit. |
/// | `MI_FREE_USE_PAGEMAP` | `MI_FREE_USE_PAGEMAP=1` | Always use the page map in `mi_free`; only for systems that do not support large aligned OS allocations well. |
/// | `MI_OPT_FREE_SMALL` | `MI_OPT_FREE_SMALL=0,1` | Use mi_free_small() without a page map lookup; set to `OFF` if mi_free_sized() can be called with a wrong size. Not available in secure or guarded builds. |
/// | `MI_MTE` | `MI_MTE=1,2` | Memory tagging on arm64 (experimental): `PREFER` (1, if available at runtime) or `ON` (2, required at runtime). See \ref memory_tagging. |
/// | `MI_PAC` | `MI_PAC=0..2` | Sign internal pointers: `WEAK` (1, software process key) or `ON` (2, arm64 pointer authentication, required at runtime). `DEFAULT` is `ON` with `MI_MTE=ON`. See \ref pointer_authentication. |
/// | `MI_SECURE_NO_STATIC_GUARD` | `MI_SECURE_NO_STATIC_GUARD=1` | No guard pages around the static process data in secure mode (for example with a conservative garbage collector); the sealed data stays read-only. |
/// | `MI_OSX_INTERPOSE` | `MI_OSX_INTERPOSE=1` | Use interposing to override `malloc` on macOS (`ON`). |
/// | `MI_OSX_ZONE` | `MI_OSX_ZONE=1` | Use a malloc zone to override `malloc` on macOS (`ON`). |
/// | `MI_WIN_REDIRECT` | `MI_WIN_NOREDIRECT` | Use the `mimalloc-redirect` module to override `malloc` with the DLL on Windows (`ON`). See \ref override_on_windows. |
/// | `MI_WIN_INIT` | `MI_WIN_INIT_USE_<mode>=1` | Windows initialization: `CRT_TLS` (default), `RAW_DLLMAIN`, `TLS_DLLMAIN`, or `FLS` (legacy). |
/// | `MI_TLS_MODEL` | `MI_TLS_MODEL_<model>=1` | Thread-local storage model: `LOCAL`, `LOCAL_DYNAMIC` (`dlopen` compatible), `PTHREADS`, `WIN32`, or `FIXED`. `DEFAULT` selects the best model for the platform. |
/// | `MI_TLS_RECURSE_GUARD` | `MI_TLS_RECURSE_GUARD=1` | Check for recursion on thread-local access (with `MI_TLS_MODEL=LOCAL`). |
/// | `MI_LIBC_MUSL` | `MI_LIBC_MUSL=1` | Enable when linking with musl libc. |
/// | `MI_OPT_ARCH` | | Architecture specific optimizations in release builds: `ON` (x64: `haswell` with `avx2`, arm64: `armv8.1-a`, riscv: `rv64gcb_zacas`), or one of `avx2`, `armv8.1`, `armv8.3`, `rva22`, `rva23`, `rv64gcb_zacas`, and `rv64gcb_zacas_zalasr`. `DEFAULT` is `ON` on arm64. |
/// | `MI_OPT_SIMD` | `MI_OPT_SIMD=1` | Use SIMD instructions (requires `MI_OPT_ARCH`). |
/// | `MI_USE_CXX` | | Compile as C++. `DEFAULT` is `ON` for MSVC, clang-cl, and Intel compilers. |
/// | `MI_DEBUG_TSAN` | `MI_TSAN=1` | Build with the thread sanitizer (clang). |
/// | `MI_DEBUG_UBSAN` | `MI_UBSAN=1` | Build with the undefined-behavior sanitizer (clang++, debug builds). |
/// | `MI_DEBUG_FUZZ` | | Build with fuzzing instrumentation and the libFuzzer test (clang). |
/// | `MI_EXTRA_CPPDEFS` | | Extra preprocessor definitions, as `-DMI_EXTRA_CPPDEFS="opt1=val1;opt2=val2"`. |
/// | `MI_SEE_ASM` | | Generate assembly listings. |
/// | `MI_BUILD_SHARED` | | Build the shared library (`ON`). |
/// | `MI_BUILD_STATIC` | | Build the static library (`ON`). |
/// | `MI_BUILD_OBJECT` | | Build the single object file (`ON`). |
/// | `MI_BUILD_TESTS` | | Build the tests (`ON`). |
/// | `MI_INSTALL_TOPLEVEL` | | Install the headers, static library, and CMake files directly in the install prefix instead of versioned `mimalloc-<version>` directories. |
/// | `MI_NO_LIB_SUFFIX` | | Do not add suffixes like `-debug`, `-secure`, or `-mte` to the library name. |
/// | `MI_NO_USE_CXX`, `MI_NO_OPT_ARCH` | | Negated `MI_USE_CXX` and `MI_OPT_ARCH` (for vcpkg features); these take priority. |
///
/// Other options, like `MI_SECURE_FULL` or `MI_TRACK_VALGRIND`, are deprecated and map onto the options above.
///
/// Further C preprocessor definitions that can be useful:
///
/// | C define | Description |
/// |----------|-------------|
/// | `MI_PROCESS_INIT_HOOK=<fun>` | Call `extern "C" void <fun>(void)` at the end of process initialization, before reserving huge OS pages or OS memory. The hook can set options, reserve arenas, and allocate. |
/// | `MI_DEFAULT_<OPTION>=<n>` | Set the default of a runtime option, for example `MI_DEFAULT_ARENA_RESERVE` (in KiB) or `MI_DEFAULT_VERBOSE`. Supported for a subset of options (see `src/util/options.c`). |
/// | `mi_decl_export` | Export attribute of the API, for example `__attribute__((visibility("default")))` to export the API from a static library built with `-fvisibility=hidden`. |
///
/// These can be passed through CMake with `MI_EXTRA_CPPDEFS`, for example `-DMI_EXTRA_CPPDEFS="MI_PROCESS_INIT_HOOK=my_init"`.

/// \defgroup theap Thread-local heaps
/// __v3__: Thread local heaps.
///
/// The use of thread-local heaps is discouraged and only recommended
/// for special cases like runtime systems that keep their own thread-local
/// state.
/// The "theaps" are thread-local heaps that __v3__ uses internally
/// to implement efficient first-class heaps.
///
/// __v1__,__v2__: the `mi_heap_t` heaps in v1/v2 are exactly these `mi_theap_t`
/// theaps in v3.
/// \{

/// Type of thread-local heaps.
struct mi_theap_s;

/// Type of thread-local heaps.
typedef struct mi_theap_s mi_theap_t;

/// @brief Return the thread-local theap for the given heap.
/// @param heap The owning heap.
/// @return The theap that serves thread-local allocations for the given `heap`.
/// This can be used by runtime systems to request the thread-local theap
/// once and then use it in its allocation functions (like mi_theap_malloc() or mi_theap_malloc_small() ) to avoid re-looking up
/// the theap at each allocation call.
/// This creates the theap of \a heap for the calling thread if needed (see mi_thread_heap_release() before a mi_heap_delete()).
///
/// This is never NULL: if the theap could not be created, or if the current
/// thread has already terminated (after mi_thread_done()), a special empty theap is
/// returned instead. Allocation through such an empty theap returns NULL
/// (and mi_theap_get_heap() returns NULL for it).
mi_theap_t* mi_heap_get_theap(mi_heap_t* heap);

/// @brief Return the heap that owns a theap.
/// @param theap The thread-local theap.
/// @return The owning heap, or NULL if `theap` is NULL or an empty theap (see mi_heap_get_theap()).
/// This can be used to check if mi_heap_get_theap() returned a usable theap.
mi_heap_t* mi_theap_get_heap(const mi_theap_t* theap);

/// Release outstanding resources in a specific theap.
void mi_theap_collect(mi_theap_t* theap, bool force);

/// **experimental**: Abandon a theap's pages and delete the theap, preserving its heap and live blocks.
/// Only the owning thread may call this function.
void mi_theap_delete(mi_theap_t* theap);

/// **experimental**: Abandon all pages, preserving the theap and live blocks for reuse.
/// The owner must be the calling thread or quiescent outside mimalloc.
/// Heap and theap deletion must not run concurrently.
void mi_theap_quiescent_abandon(mi_theap_t* theap);

/// Set the default thread-local theap to use in the current thread for mi_malloc() et al.
/// @param theap  The new default theap, or NULL to restore the theap of the main heap (mi_heap_main()).
/// @returns The previous default theap.
/// By default it will point to the theap belonging to the main heap (mi_heap_main()).
/// A theap handle is only valid as long as its heap is not deleted (see mi_heap_delete()), so
/// do not keep the returned theap to restore it later if its heap can be deleted in the meantime;
/// use NULL to restore the main theap instead.
mi_theap_t* mi_theap_set_default(mi_theap_t* theap);

/// Get the default theap that is used for mi_malloc() et al. for the current thread.
/// @returns The current default theap.
mi_theap_t* mi_theap_get_default();

/// Allocate in a specific theap.
/// @see mi_malloc()
void* mi_theap_malloc(mi_theap_t* theap, size_t size);

/// Allocate a small object in a specific theap.
/// \a size must be smaller or equal to MI_SMALL_SIZE_MAX().
/// @see mi_malloc_small()
void* mi_theap_malloc_small(mi_theap_t* theap, size_t size);

/// As mi_wmalloc_small(), using a non-NULL theap belonging to the calling thread.
/// \a wsize must not exceed #MI_SMALL_WSIZE_MAX.
void* mi_theap_wmalloc_small(mi_theap_t* theap, size_t wsize);

/// As mi_wzalloc_small(), using a non-NULL theap belonging to the calling thread.
/// \a wsize must not exceed #MI_SMALL_WSIZE_MAX.
void* mi_theap_wzalloc_small(mi_theap_t* theap, size_t wsize);

/// Allocate zero-initialized in a specific heap.
/// @see mi_zalloc()
void* mi_theap_zalloc(mi_theap_t* theap, size_t size);

/// Allocate a small object in a specific theap.
/// \a size must be smaller or equal to MI_SMALL_SIZE_MAX().
/// @see mi_zalloc_small()
void* mi_theap_zalloc_small(mi_theap_t* theap, size_t size);

void* mi_theap_calloc(mi_theap_t* theap, size_t count, size_t size);
void* mi_theap_malloc_aligned(mi_theap_t* theap, size_t size, size_t alignment);
void* mi_theap_realloc(mi_theap_t* theap, void* p, size_t newsize);

/// As mi_zalloc_aligned(), using a theap belonging to the calling thread.
void* mi_theap_zalloc_aligned(mi_theap_t* theap, size_t size, size_t alignment);

/// As mi_rezalloc(), using a theap belonging to the calling thread.
void* mi_theap_rezalloc(mi_theap_t* theap, void* p, size_t oldsize, size_t newsize);

/// As mi_realloc_aligned(), using a theap belonging to the calling thread.
void* mi_theap_realloc_aligned(mi_theap_t* theap, void* p, size_t newsize, size_t alignment);

/// As mi_rezalloc_aligned(), using a theap belonging to the calling thread.
void* mi_theap_rezalloc_aligned(mi_theap_t* theap, void* p, size_t oldsize, size_t newsize, size_t alignment);

/// **experimental**: Set guarded-allocation sampling for a theap belonging to the calling thread.
/// \a sample_rate is measured in bytes: 0 disables sampling, 1 guards every eligible allocation.
/// \a seed is a reproducible sampling seed, or 0 for a random seed. Requires `MI_GUARDED`.
void mi_theap_guarded_set_sample_rate(mi_theap_t* theap, size_t sample_rate, size_t seed);

/// **experimental**: Set inclusive size bounds in bytes for guarded allocations in this theap.
/// Only the owning thread may call this function. Requires `MI_GUARDED`.
void mi_theap_guarded_set_size_bound(mi_theap_t* theap, size_t min, size_t max);

/// @deprecated Visit areas and optionally allocated blocks in a thread-local heap.
/// Prevent concurrent mutation during the visit; prefer mi_heap_visit_blocks().
/// The visitor may allocate and free as with mi_heap_visit_blocks(), and may also delete \a theap (which ends the visit).
/// @return \a true if the visit completed.
bool mi_theap_visit_blocks(const mi_theap_t* theap, bool visit_blocks, mi_block_visit_fun* visitor, void* arg);

/// \}

// ------------------------------------------------------
// Allocation with usable sizes
// ------------------------------------------------------

/// \defgroup sized Allocation with Usable Sizes
/// __v3__: Allocate or free memory while reporting the usable size in bytes.
/// The reported size always equals mi_usable_size() of the returned (or freed) pointer,
/// and can be used as the writable capacity. Size output pointers may be \a NULL.
/// Allocation size outputs are only valid on success; they need not be cleared on failure.
/// \{

/// Allocate \a size bytes and report the usable size through \a pusable_size.
/// @return The allocation, or \a NULL on failure.
/// @see mi_malloc()
void* mi_umalloc(size_t size, size_t* pusable_size);

/// Allocate \a size zero-initialized bytes and report the usable size through \a pusable_size.
/// @return The allocation, or \a NULL on failure.
/// @see mi_zalloc()
void* mi_uzalloc(size_t size, size_t* pusable_size);

/// Allocate \a count zero-initialized elements of \a size bytes and report the usable size.
/// @return The allocation, or \a NULL on failure or multiplication overflow.
/// @see mi_calloc()
void* mi_ucalloc(size_t count, size_t size, size_t* pusable_size);

/// Reallocate \a p to \a newsize bytes and report the old and new usable sizes.
/// \a pusable_size_pre is 0 for \a NULL input; \a pusable_size_post is valid on success.
/// @return The reallocated block, or \a NULL on failure without freeing \a p.
/// @see mi_realloc()
void* mi_urealloc(void* p, size_t newsize, size_t* pusable_size_pre, size_t* pusable_size_post);

/// Free \a p and report its usable size, or 0 if \a p is \a NULL.
/// @see mi_free()
void mi_ufree(void* p, size_t* pusable_size);

/// As mi_malloc_aligned(), additionally reporting the usable size on success.
void* mi_umalloc_aligned(size_t size, size_t alignment, size_t* pusable_size);

/// As mi_zalloc_aligned(), additionally reporting the usable size on success.
void* mi_uzalloc_aligned(size_t size, size_t alignment, size_t* pusable_size);

/// As mi_realloc_aligned(), additionally reporting the old and new usable sizes (as mi_urealloc()).
void* mi_urealloc_aligned(void* p, size_t newsize, size_t alignment, size_t* pusable_size_pre, size_t* pusable_size_post);

/// As mi_malloc_small(), additionally reporting the usable size on success.
/// \a size must not exceed #MI_SMALL_SIZE_MAX.
void* mi_umalloc_small(size_t size, size_t* pusable_size);

/// As mi_zalloc_small(), additionally reporting the usable size on success.
/// \a size must not exceed #MI_SMALL_SIZE_MAX.
void* mi_uzalloc_small(size_t size, size_t* pusable_size);

/// \}

/// \defgroup posix Posix
///  `mi_` prefixed implementations of various Posix, Unix, and C++ allocation functions.
///  Defined for convenience as all redirect to the regular mimalloc API.
///
/// \{

void* mi__expand(void* p, size_t newsize);

size_t mi_malloc_size(const void* p);
size_t mi_malloc_good_size(size_t size);
size_t mi_malloc_usable_size(const void *p);

int mi_posix_memalign(void** p, size_t alignment, size_t size);
int mi__posix_memalign(void** p, size_t alignment, size_t size);
void* mi_memalign(size_t alignment, size_t size);
void* mi_valloc(size_t size);
void* mi_pvalloc(size_t size);

/// Corresponds to C11 [aligned_alloc](https://en.cppreference.com/w/c/memory/aligned_alloc).
/// Same as mi_malloc_aligned().
void* mi_aligned_alloc(size_t alignment, size_t size);

/// Corresponds to C23 [free_aligned_sized](https://en.cppreference.com/w/c/memory/free_aligned_sized).
/// Same as mi_free_sized_aligned() (but note the switched \a alignment and \a size arguments!).
void mi_free_aligned_sized(void* p, size_t alignment, size_t size);

unsigned short* mi_wcsdup(const unsigned short* s);
unsigned char*  mi_mbsdup(const unsigned char* s);
int mi_dupenv_s(char** buf, size_t* size, const char* name);
int mi_wdupenv_s(unsigned short** buf, size_t* size, const unsigned short* name);

/// Correspond s to [reallocarray](https://www.freebsd.org/cgi/man.cgi?query=reallocarray&sektion=3&manpath=freebsd-release-ports)
/// in FreeBSD.
void* mi_reallocarray(void* p, size_t count, size_t size);

/// Corresponds to [reallocarr](https://man.netbsd.org/reallocarr.3) in NetBSD.
int   mi_reallocarr(void* p, size_t count, size_t size);

void* mi_aligned_recalloc(void* p, size_t newcount, size_t size, size_t alignment);
void* mi_aligned_offset_recalloc(void* p, size_t newcount, size_t size, size_t alignment, size_t offset);

/// @brief Free a block that was allocated with a known size.
/// @param p The pointer that was allocated with \a size bytes (or \a NULL )
/// @param size The size in bytes.
/// __v3__: this can improve performance for objects with a \a size < MI_SMALL_SIZE_MAX()
/// as it will use mi_free_small() internally. Always use this if possible.
/// Corresponds to C23 [free_sized](https://en.cppreference.com/w/c/memory/free_sized).
/// Note: it is not allowed to use mi_free_sized() for aligned allocations,
/// use mi_free_sized_aligned() (or mi_free()) instead.
/// @see mi_free_tp()
/// @see mi_free_csize()
/// @see mi_free_sized_aligned()
void mi_free_sized(void* p, size_t size);

/// @brief Free an object that was allocated aligned.
/// @param p The pointer to the object (or \a NULL )
/// @param size The size of the object as allocated.
/// @param alignment The requested alignment at the allocation.
/// This can be faster than using mi_free() for aligned allocations.
void mi_free_sized_aligned(void* p, size_t size, size_t alignment);

/// @brief Free an object that was allocated aligned.
/// @param p The pointer to the object (or \a NULL )
/// @param alignment The requested alignment at the allocation.
/// At this time just defers to mi_free() but it can be optimized in the future for aligned allocations.
void mi_free_aligned(void* p, size_t alignment);

/// @deprecated Use mi_free_sized().
void mi_free_size(void* p, size_t size);

/// @deprecated Use mi_free_sized_aligned().
void mi_free_size_aligned(void* p, size_t size, size_t alignment);

/// \}

/// \defgroup cpp C++ wrappers
/// `mi_` prefixed implementations of various C++ allocation functions.
///
///  These use C++ semantics on out-of-memory, generally calling
///  `std::get_new_handler` and raising a `std::bad_alloc` exception on failure.
///
///  Note: use the `mimalloc-new-delete.h` header to override the \a new
///        and \a delete operators globally. The wrappers here are mostly
///        for convenience for library writers that need to interface with
///        mimalloc from C++.
///
///  Note: these functions are declared `extern "C"`. With MSVC, code that calls them
///        directly and catches `std::bad_alloc` must be compiled with `/EHs` instead
///        of the default `/EHsc`, as `/EHsc` assumes `extern "C"` functions never throw.
///
///  Note: the `mi_new` functions return memory aligned to #MI_NEW_ALIGN (16) for sizes of at least #MI_NEW_ALIGN
///        (even if mimalloc is built with a smaller `MI_MAX_ALIGN_SIZE` (16 by default)), and to the largest
///        power of two not exceeding the size for smaller sizes. Use mi_new_aligned() for larger alignments.
///        The `mimalloc-new-delete.h` header uses aligned allocation if the
///        default C++ `new` alignment (`__STDCPP_DEFAULT_NEW_ALIGNMENT__`) is larger.
///
/// \{

/// The alignment guaranteed by the `mi_new` functions for sizes of at least `MI_NEW_ALIGN`.
#define MI_NEW_ALIGN  16

/// like mi_malloc(), but when out of memory, use `std::get_new_handler` and raise `std::bad_alloc` exception on failure.
void* mi_new(std::size_t n) noexcept(false);

/// like mi_mallocn(), but when out of memory, use `std::get_new_handler` and raise `std::bad_alloc` exception on failure.
void* mi_new_n(size_t count, size_t size) noexcept(false);

/// like mi_malloc_aligned(), but when out of memory, use `std::get_new_handler` and raise `std::bad_alloc` exception on failure.
void* mi_new_aligned(std::size_t n, std::align_val_t alignment) noexcept(false);

/// like `mi_malloc`, but when out of memory, use `std::get_new_handler` but return \a NULL on failure.
void* mi_new_nothrow(size_t n);

/// like `mi_malloc_aligned`, but when out of memory, use `std::get_new_handler` but return \a NULL on failure.
void* mi_new_aligned_nothrow(size_t n, size_t alignment);

/// like mi_realloc(), but when out of memory, use `std::get_new_handler` and raise `std::bad_alloc` exception on failure.
void* mi_new_realloc(void* p, size_t newsize);

/// like mi_reallocn(), but when out of memory, use `std::get_new_handler` and raise `std::bad_alloc` exception on failure.
void* mi_new_reallocn(void* p, size_t newcount, size_t size);

/// As mi_new(), allocating from the specified heap.
void* mi_heap_alloc_new(mi_heap_t* heap, size_t size);

/// As mi_new_n(), allocating \a count elements of \a size bytes from the specified heap.
void* mi_heap_alloc_new_n(mi_heap_t* heap, size_t count, size_t size);

/// As mi_new_aligned(), allocating from the specified heap.
void* mi_heap_alloc_new_aligned(mi_heap_t* heap, size_t size, size_t alignment);

/// As mi_new(), using a theap belonging to the calling thread.
void* mi_theap_alloc_new(mi_theap_t* theap, size_t size);

/// As mi_new_n(), using a theap belonging to the calling thread.
void* mi_theap_alloc_new_n(mi_theap_t* theap, size_t count, size_t size);

/// As mi_new_nothrow(), using a theap belonging to the calling thread.
/// @return The allocation, or \a NULL on failure.
void* mi_theap_alloc_new_nothrow(mi_theap_t* theap, size_t size);

/// \a std::allocator implementation for mimalloc for use in STL containers.
/// For example:
/// ```
/// std::vector<int, mi_stl_allocator<int> > vec;
/// vec.push_back(1);
/// vec.pop_back();
/// ```
template<class T> struct mi_stl_allocator { }

/// \}

/*! \page build Building

Checkout the sources from GitHub:
```
git clone https://github.com/microsoft/mimalloc
```

## Windows

Open `ide/vs2022/mimalloc.sln` in Visual Studio 2022 and build.
The `mimalloc-lib` project builds a static library (in `out/msvc-x64`), while the
`mimalloc-override-dll` project builds a DLL for overriding malloc
in the entire program.

## Linux, macOS, BSD, etc.

We use [`cmake`](https://cmake.org) as the build system:

```
> mkdir -p out/release
> cd out/release
> cmake ../..
> make
```
This builds the library as a shared (dynamic)
library (`.so` or `.dylib`), a static library (`.a`), and
as a single object file (`.o`).

`> sudo make install` (install the library and header files in `/usr/local/lib`  and `/usr/local/include`)

You can build the debug version which does many internal checks and
maintains detailed statistics as:

```
> mkdir -p out/debug
> cd out/debug
> cmake -DCMAKE_BUILD_TYPE=Debug ../..
> make
```

This will name the shared library as `libmimalloc-debug.so`.

Finally, you can build a _secure_ version that uses guard pages, encrypted free lists, etc., as:

```
> mkdir -p out/secure
> cd out/secure
> cmake -DMI_SECURE=ON ../..
> make
```

This will name the shared library as `libmimalloc-secure.so`.
Use `ccmake ../..` or `cmake ../.. -LH` to see all the available build options (see also \ref build_options).

The examples use the default compiler. If you like to use another, use:

```
> CC=clang CXX=clang++ cmake ../..
```

## CMake with Visual Studio

You can also use cmake on Windows. Open a Visual Studio 2022 development prompt
and invoke `cmake` with the right [generator](https://cmake.org/cmake/help/latest/generator/Visual%20Studio%2017%202022.html)
and architecture, like:

```
> cmake ..\.. -G "Visual Studio 17 2022" -A x64 -DMI_OVERRIDE=ON
```

The cmake build type is specified when actually building, for example:

```
> cmake --build . --config=Release
```

You can also install the [LLVM toolset](https://learn.microsoft.com/en-us/cpp/build/clang-support-msbuild?view=msvc-170#install-1)
on Windows to build with the `clang-cl` compiler directly:

```
> cmake ../.. -G "Visual Studio 17 2022" -T ClangCl
```

## Emscripten

Build for WebAssembly with [Emscripten](https://emscripten.org) using `emcmake`.
Add `-pthread` to the compiler flags for a multi-threaded build. Tests run under `node`:

```
> emcmake cmake ../.. -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS=-pthread
> cmake --build .
> ctest
```

When linking, use `-sALLOW_MEMORY_GROWTH`, as mimalloc reserves arena memory up front.
This option is added automatically when linking with the CMake target or `pkg-config`.
Also use `-pthread` if mimalloc was built with it.
Under `node`, pass host environment variables with `-sNODE_HOST_ENV`, or set `ENV`
in the JavaScript module. The \ref security_environment "environment policy" still applies.

## Single Source

You can also directly build the single `src/static.c` file as part of your project without
needing `cmake` at all. Make sure to also add the mimalloc `include` directory to the include path.

*/

/*! \page using Using the Library

The preferred usage is including `<mimalloc.h>`, linking with
the shared- or static library, and using the `mi_malloc` API exclusively for allocation. For example,
```
> gcc -o myprogram -lmimalloc myfile.c
```

Or, if you like a single source build, just include `src/static.c` in the build:
```
> gcc -O2 -Imimalloc/include -o myprogram mimalloc/src/static.c myfile.c
```

mimalloc uses only safe OS calls (`mmap` and `VirtualAlloc`) and can co-exist
with other allocators linked to the same program.

The model of using the `mi_` prefixed API is not always possible
though in existing programs that already use the standard malloc interface,
and another option is to \ref overrides "override" the standard malloc interface
completely and redirect all calls to the _mimalloc_ library instead.

## CMake

If you use `cmake`, you can simply use:
```
find_package(mimalloc CONFIG REQUIRED)
```
in your `CMakeLists.txt` to find a locally installed mimalloc. Then use either:
```
target_link_libraries(myapp PUBLIC mimalloc)
```
to link with the shared (dynamic) library, or:
```
target_link_libraries(myapp PUBLIC mimalloc-static)
```
to link with the static library. See the test targets in `CMakeLists.txt` for examples.

## Vcpkg

With the [vcpkg](https://learn.microsoft.com/en-us/vcpkg/get_started/get-started) package manager
you can add mimalloc to a project with a `vcpkg.json` manifest as:

```
> vcpkg add port mimalloc
```

or install it globally with `vcpkg install mimalloc`. Use `mimalloc[override]` to override
the standard malloc, or `mimalloc[secure]` for \ref security "secure mode". Use it from `cmake` as:

```
find_package(mimalloc CONFIG REQUIRED)
target_link_libraries(main PRIVATE $<IF:$<TARGET_EXISTS:mimalloc-static>,mimalloc-static,mimalloc>)
```

When linking statically, enable C++ in your project (e.g. `project(main C CXX)`) since the port may compile mimalloc as C++.
The port is maintained in the vcpkg repository; please open an issue or pull request there if it is out of date.
See [`contrib/vcpkg`](https://github.com/microsoft/mimalloc/tree/dev3/contrib/vcpkg) to build a custom variant of the port.

## C++

For best performance in C++ programs, it is also recommended to override the
global `new` and `delete` operators. For convenience, mimalloc provides
[`mimalloc-new-delete.h`](https://github.com/microsoft/mimalloc/blob/dev3/include/mimalloc-new-delete.h) which does this for you -- just include it in a single(!) source file in your project.
Do not include it when statically overriding (e.g. linking with `mimalloc.o`), as that already defines these operators
(unless mimalloc is built with `-DMI_OVERRIDE_CXX=OFF`).

In C++, mimalloc also provides the `mi_stl_allocator` struct which implements the `std::allocator`
interface. For example:
```
std::vector<some_struct, mi_stl_allocator<some_struct>> vec;
vec.push_back(some_struct());
```

## Rust

The [`mimalloc`](https://crates.io/crates/mimalloc) crate on crates.io builds mimalloc
from the sources and can be used as the global allocator:

```
[dependencies]
mimalloc = "3"
```
```
#[global_allocator]
static GLOBAL: mimalloc::MiMalloc = mimalloc::MiMalloc;
```

Build options are enabled as features (e.g. `features = ["secure_basic"]`), or passed as C defines
in the `MIMALLOC_DEFINES` environment variable. The crate also provides first-class heaps and arenas.
See [`contrib/rust/README.md`](https://github.com/microsoft/mimalloc/tree/dev3/contrib/rust/README.md) for details.
To use the latest sources from the repository instead, use a git dependency, e.g.
`mimalloc = { git = "https://github.com/microsoft/mimalloc", branch = "dev3" }`.

## Swift

The `Package.swift` package (Swift 6.2 or later, on Linux or macOS) builds mimalloc from the sources and, by default,
overrides `malloc` for the whole process. Add the product to an executable target:

```
dependencies: [ .package(url: "https://github.com/microsoft/mimalloc", from: "3.7.2") ],
targets: [ .executableTarget(name: "MyServer", dependencies: [.product(name: "mimalloc", package: "mimalloc")]) ]
```

Build options are selected with traits (e.g. `traits: ["Override", "SecureBasic"]`), or passed as C defines
in the `MIMALLOC_DEFINES` environment variable. On Windows, use the \ref override_on_windows "dynamic override" instead.
See [`contrib/swift/README.md`](https://github.com/microsoft/mimalloc/tree/dev3/contrib/swift/README.md) for details.

## Debug Mode

When _mimalloc_ is built using debug mode (`-DCMAKE_BUILD_TYPE=Debug`), or with
`-DMI_DEBUG=ON` explicitly, various checks are done at runtime to catch development errors.

- All objects have padding at the end to detect byte-precise heap block overflows.
- Double frees and freeing invalid heap pointers are detected.
- Corrupted free lists and some forms of use-after-free are detected.

*/

/*! \page environment Environment Options

You can pass environment variables to print verbose messages (`MIMALLOC_VERBOSE=1`)
and statistics (`MIMALLOC_SHOW_STATS=1`). Debug builds provide the most detail.
Elevated processes ignore these variables; see \ref security_environment "Secure Environment Options".
```
> env MIMALLOC_SHOW_STATS=1 ./cfrac 175451865205073170563711388363

175451865205073170563711388363 = 374456281610909315237213 * 468551

subproc 0
 blocks          peak       total     current       block      total#
  bin S    4:    75.3 KiB    55.2 MiB     0          32   B       1.8 M    ok
  bin S    6:    31.0 KiB   180.4 KiB     0          48   B       3.8 K    ok
  bin S    8:    64   B      64   B       0          64   B       1        ok
  bin S    9:   160   B     160   B       0          80   B       2        ok
  bin S   17:     1.2 KiB     1.2 KiB     0         320   B       4        ok
  bin S   21:   640   B       3.1 KiB     0         640   B       5        ok
  bin S   33:     5.0 KiB     5.0 KiB     0           5.0 KiB     1        ok

  binned    :    84.2 Ki     41.5 Mi      0                                ok
  huge      :     0           0           0                                ok
  total     :    84.2 KiB    41.5 MiB     0
  malloc req:                29.7 MiB

 pages           peak       total     current       block      total#
  touched   :   152.8 KiB   152.8 KiB   152.8 KiB
  pages     :     8          14           0                                ok
  abandoned :     1         249           0                                ok
  reclaima  :     0
  reclaimf  :   249
  reabandon :     0
  waits     :     0
  extended  :    38
  retire    :    35
  searches  :     0.7 avg

 arenas          peak       total     current       block      total#
  reserved  :     1.0 GiB     1.0 GiB     1.0 GiB
  committed :     4.8 MiB     4.8 MiB     4.4 MiB
  reset     :     0
  purged    :   385.5 Ki
  arenas    :     1
  rollback  :     0
  mmaps     :     3
  commits   :     0
  resets    :     1
  purges    :     2
  guarded   :     0
  heaps     :     1           1           1

 process         peak       total     current       block      total#
  threads   :     1           1           1
  numa nodes:     1
  elapsed   :     0.553 s
  process   : user: 0.557 s, system: 0.013 s, faults: 29, peak rss: 2.1 MiB, peak commit: 4.8 MiB
```

## Common Options

You can set further options either programmatically (using mi_option_set(), see \ref options), or via environment variables.
Elevated processes ignore all environment options. Secure builds also restrict which environment
options are accepted; see \ref security_environment "Secure Environment Options".

Common options:

- `MIMALLOC_SHOW_STATS=1`: show statistics when the program terminates.
- `MIMALLOC_VERBOSE=1`: show verbose messages (including statistics).
- `MIMALLOC_SHOW_ERRORS=1`: show error and warning messages.

Advanced options:

- `MIMALLOC_ARENA_EAGER_COMMIT=2`: turns on eager commit for the large arenas (usually 1GiB) from which mimalloc
   allocates segments and pages. Set this to 2 (default) to
   only enable this on overcommit systems (e.g. Linux). Set this to 1 to enable explicitly on other systems
   as well (like Windows or macOS) which may improve performance (as the whole arena is committed at once).
   Note that eager commit only increases the commit but not the actual the peak resident set
   (rss) so it is generally ok to enable this.
- `MIMALLOC_PURGE_DELAY=N`: the delay in `N` milli-seconds (by default `1000` in v3) after which mimalloc will purge
   OS pages that are not in use. This signals to the OS that the underlying physical memory can be reused which
   can reduce memory fragmentation especially in long running (server) programs. Setting `N` to `0` purges immediately when
   a page becomes unused which can improve memory usage but also decreases performance.
   Setting it to `-1` disables purging completely.
- `MIMALLOC_PURGE_DECOMMITS=1`: By default "purging" memory means unused memory is decommitted (`MEM_DECOMMIT` on Windows,
   `MADV_DONTNEED` (which decresease rss immediately) on `mmap` systems). Set this to 0 to instead "reset" unused
   memory on a purge (`MEM_RESET` on Windows, generally `MADV_FREE` (which does not decrease rss immediately) on `mmap` systems).
   Mimalloc generally does not "free" OS memory but only "purges" OS memory, in other words, it tries to keep virtual
   address ranges and decommits within those ranges (to make the underlying physical memory available to other processes).

Further options for large workloads and services:

- `MIMALLOC_ALLOW_THP=[0,1,2]`: When set to `0`, transparent huge pages (THP) are disabled
   for the process. Otherwise they are enabled when the [OS THP policy][linux-thp]
   permits them (`[always]` or `[madvise]`). With `2` (the default on Linux), mimalloc v3
   also uses a default minimal purge size of 2 MiB to avoid splitting transparent
   huge pages during purging. This can improve performance but increase resident memory.
   Android defaults to `0` to reduce resident memory.
- `MIMALLOC_USE_NUMA_NODES=N`: pretend there are at most `N` NUMA nodes. If not set, the actual NUMA nodes are detected
   at runtime. Setting `N` to 1 may avoid problems in some virtual environments. Also, setting it to a lower number than
   the actual NUMA nodes is fine and will only cause threads to potentially allocate more memory across actual NUMA
   nodes (but this can happen in any case as NUMA local allocation is always a best effort but not guaranteed).
- `MIMALLOC_ALLOW_LARGE_OS_PAGES=0`: Set to 1 to use large OS pages (2 or 4 MiB) when available; for some workloads this can
   significantly improve performance. However, large OS pages cannot be purged or shared with other processes so may lead
   to increased memory usage in some cases.
   Use `MIMALLOC_VERBOSE` to check if the large OS pages are enabled -- usually one needs
   to explicitly give permissions for large OS pages (as on [Windows][windows-huge] and [Linux][linux-huge]). However, sometimes
   the OS is very slow to reserve contiguous physical memory for large OS pages so use with care on systems that
   can have fragmented memory (for that reason, we generally recommend to use `MIMALLOC_RESERVE_HUGE_OS_PAGES` instead whenever possible).
- `MIMALLOC_RESERVE_HUGE_OS_PAGES=N`: where `N` is the number of 1GiB _huge_ OS pages. This reserves the huge pages at
   startup and sometimes this can give a large (latency) performance improvement on big workloads.
   Usually it is better to not use `MIMALLOC_ALLOW_LARGE_OS_PAGES=1` in combination with this setting. Just like large
   OS pages, use with care as reserving
   contiguous physical memory can take a long time when memory is fragmented (but reserving the huge pages is done at
   startup only once).
   Note that we usually need to explicitly give permission for huge OS pages (as on [Windows][windows-huge] and [Linux][linux-huge])).
   The huge pages are usually allocated evenly among NUMA nodes.
   We can use `MIMALLOC_RESERVE_HUGE_OS_PAGES_AT=N` where `N` is the numa node (starting at 0) to allocate all
   the huge pages at a specific numa node instead.

Use caution when using `fork` in combination with either large or huge OS pages: on a fork, the OS uses copy-on-write
for all pages in the original process including the huge OS pages. When any memory is now written in that area, the
OS will copy the entire 1GiB huge page (or 2MiB large page) which can cause the memory usage to grow in large increments.

In a multi-threaded program, POSIX only allows a child created by `fork` to call async-signal-safe functions.
mimalloc still supports a child that keeps allocating (and creating threads): it holds its locks across a fork, and the pages
of the threads that do not exist in the child are abandoned (where memory that such threads were updating at the fork may leak).
However, the child should not delete or destroy a heap (`mi_heap_delete`, `mi_heap_destroy`) that other threads were
using at the time of the fork, as that may wait forever on a page that such a thread was freeing into.

See \ref options for the full list of environment options.

[linux-thp]: https://docs.redhat.com/en/documentation/red_hat_enterprise_linux/7/html/performance_tuning_guide/sect-red_hat_enterprise_linux-performance_tuning_guide-configuring_transparent_huge_pages
[linux-huge]: https://access.redhat.com/documentation/en-us/red_hat_enterprise_linux/5/html/tuning_and_optimizing_red_hat_enterprise_linux_for_oracle_9i_and_10g_databases/sect-oracle_9i_and_10g_tuning_guide-large_memory_optimization_big_pages_and_huge_pages-configuring_huge_pages_in_red_hat_enterprise_linux_4_or_5
[windows-huge]: https://docs.microsoft.com/en-us/sql/database-engine/configure-windows/enable-the-lock-pages-in-memory-option-windows?view=sql-server-2017

*/

/*! \page overrides Overriding Standard Malloc

Overriding the standard `malloc` (and `new`) can be done either _dynamically_ or _statically_.

## Static override

On Unix-like systems, link the final program with the single object file
`mimalloc.o` to override the standard malloc interface. Link it as the first object
so that its definitions take precedence over library archives:

```
> gcc -o myprogram mimalloc.o myfile1.c ...
```

Another approach, available on all platforms, is to link statically and include
[`mimalloc-override.h`](https://github.com/microsoft/mimalloc/blob/dev3/include/mimalloc-override.h)
in each source file to redefine `malloc` and related functions. This is reliable
only when all sources are under your control; otherwise pointers from different
heaps may be mixed.

On Windows, static overriding requires the static CRT release runtime (`/MT`) and
the `mimalloc(-debug).obj` object, linked before the CRT library. The debug CRT
(`/MTd`) is not supported. Static overrides cover the `malloc` family, `_aligned_*`,
`_expand`, `_msize`, `_strdup`, and `_wcsdup`.
Other CRT functions returning allocated memory, including `_dupenv_s`,
`_getcwd(NULL,...)`, `_fullpath(NULL,...)`, and `_tempnam`, still use the CRT heap;
their results cannot be freed with the overridden `free`.
Use dynamic overriding or the `mi_` equivalents, such as mi_dupenv_s(), where available.

## Dynamic override

This is the recommended way to override the standard malloc interface.

### Dynamic Override on Linux, BSD

On these ELF-based systems we preload the mimalloc shared
library so all calls to the standard `malloc` interface are
resolved to the _mimalloc_ library.
```
> env LD_PRELOAD=/usr/lib/libmimalloc.so myprogram
```

You can set extra environment variables to check that mimalloc is running,
like:
```
> env MIMALLOC_VERBOSE=1 LD_PRELOAD=/usr/lib/libmimalloc.so myprogram
```
or show statistics when the program terminates:
```
> env MIMALLOC_SHOW_STATS=1 LD_PRELOAD=/usr/lib/libmimalloc.so myprogram
```

### Dynamic Override on macOS

On macOS we can also preload the mimalloc shared
library so all calls to the standard `malloc` interface are
resolved to the _mimalloc_ library.
```
> env DYLD_INSERT_LIBRARIES=/usr/lib/libmimalloc.dylib myprogram
```

Note that certain security restrictions may apply when doing this from
the [shell](https://stackoverflow.com/questions/43941322/dyld-insert-libraries-ignored-when-calling-application-through-bash).


\anchor override_on_windows

### Dynamic Override on Windows

We use a separate redirection DLL to redirect malloc/free calls that go through
the dynamic C runtime allocator, including calls from other DLLs and libraries.
This low-level interception can be used in large programs containing third-party components.
There are four requirements to make the overriding work well:

1. Use the C-runtime library as a DLL (using the `/MD` or `/MDd` switch).

2. Link your program explicitly with the `mimalloc.dll.lib` export library for the `mimalloc.dll`.
   (which must be compiled with `-DMI_OVERRIDE=ON`, which is the default though).
   To ensure the `mimalloc.dll` is actually loaded at run-time it is easiest
   to insert some call to the mimalloc API in the `main` function, like `mi_version()`
   (or use the `/include:mi_version` switch on the linker command, or
   similarly, `#pragma comment(linker, "/include:mi_version")` in some source file).
   See the `mimalloc-test-override` project for an example on how to use this.

3. The `mimalloc-redirect.dll` must be put in the same directory as the main
   `mimalloc.dll` at runtime (as it is a dependency of that DLL).
   The redirection DLL ensures that all calls to the C runtime malloc API get
   redirected to mimalloc functions (which reside in `mimalloc.dll`).

4. Ensure the `mimalloc.dll` comes as early as possible in the import
   list of the final executable (so it can intercept all potential allocations).
   You can use `minject -l <exe>` to check this if needed.

For best performance on Windows with C++, it
is also recommended to also override the `new`/`delete` operations (by including
[`mimalloc-new-delete.h`](https://github.com/microsoft/mimalloc/blob/dev3/include/mimalloc-new-delete.h)
a single(!) source file in your project).

The environment variable `MIMALLOC_DISABLE_REDIRECT=1` can be used to disable dynamic
overriding at run-time. Use `MIMALLOC_VERBOSE=1` to check if mimalloc was successfully
redirected.

For different platforms than x64, you may need a specific
[redirection DLL](https://github.com/microsoft/mimalloc/tree/dev3/bin).
Furthermore, we cannot always re-link an executable or ensure `mimalloc.dll` comes
first in the import table. In such cases the
[`minject`](https://github.com/microsoft/mimalloc/tree/dev3/bin) tool can be used
to patch the executable's import tables.


## List of Overrides:

The specific functions that get redirected to the _mimalloc_ library are:

```
// C
void*  malloc(size_t size);
void*  calloc(size_t size, size_t n);
void*  realloc(void* p, size_t newsize);
void   free(void* p);

void*  aligned_alloc(size_t alignment, size_t size);
char*  strdup(const char* s);
char*  strndup(const char* s, size_t n);
char*  realpath(const char* fname, char* resolved_name);

// C23
void   free_sized(void* p, size_t size);
void   free_aligned_sized(void* p, size_t alignment, size_t size);

// C++
void   operator delete(void* p);
void   operator delete[](void* p);

void*  operator new(std::size_t n) noexcept(false);
void*  operator new[](std::size_t n) noexcept(false);
void*  operator new( std::size_t n, std::align_val_t align) noexcept(false);
void*  operator new[]( std::size_t n, std::align_val_t align) noexcept(false);

void*  operator new  ( std::size_t count, const std::nothrow_t& tag);
void*  operator new[]( std::size_t count, const std::nothrow_t& tag);
void*  operator new  ( std::size_t count, std::align_val_t al, const std::nothrow_t&);
void*  operator new[]( std::size_t count, std::align_val_t al, const std::nothrow_t&);

// Posix
int    posix_memalign(void** p, size_t alignment, size_t size);

// Linux
void*  memalign(size_t alignment, size_t size);
void*  valloc(size_t size);
void*  pvalloc(size_t size);
size_t malloc_usable_size(void *p);
void*  reallocf(void* p, size_t newsize);

// macOS
void   vfree(void* p);
size_t malloc_size(const void* p);
size_t malloc_good_size(size_t size);

// BSD
void*  reallocarray( void* p, size_t count, size_t size );
void*  reallocf(void* p, size_t newsize);
void   cfree(void* p);

// NetBSD
int    reallocarr(void* p, size_t count, size_t size);

// Windows
void*  _expand(void* p, size_t newsize);
size_t _msize(void* p);

void*  _malloc_dbg(size_t size, int block_type, const char* fname, int line);
void*  _realloc_dbg(void* p, size_t newsize, int block_type, const char* fname, int line);
void*  _calloc_dbg(size_t count, size_t size, int block_type, const char* fname, int line);
void*  _expand_dbg(void* p, size_t size, int block_type, const char* fname, int line);
size_t _msize_dbg(void* p, int block_type);
void   _free_dbg(void* p, int block_type);
```

*/

/*! \page security Security

There are various build options to make mimalloc more secure.

\anchor security_environment

## Secure Environment Options

With `-DMI_SECURE_ENV=ON`, only `MIMALLOC_SHOW_STATS`, `MIMALLOC_VERBOSE`, `MIMALLOC_SHOW_ERRORS`,
and `MIMALLOC_ALLOW_THP` are accepted from the environment -- all other options are ignored.

This is by default enabled for \ref secure_mode "secure mode", \ref memory_tagging "MTE", and \ref pointer_authentication "PAC".
This can be overridden by explicitly building
with `-DMI_SECURE_ENV=OFF`. Note: even with `OFF`, an elevated process ignores
all environment options. Moreover, on platforms with guard pages, a program built
with secure mode always ignores settings for large or huge OS pages
(as pinned memory cannot be guarded).
You can still set options programmatically for trusted programs.

\anchor secure_mode

## Secure Mode

_mimalloc_ can be built in secure mode using `-DMI_SECURE=OFF|BASIC|CHECKED|ON|FULL`
with CMake. These modes enable software mitigations to make mimalloc more robust
against exploits.

With `BASIC`, only mitigations with a small performance impact are added
(usually less than 5%):

- Internal metadata, including the page map and static data, is surrounded by guard
  pages so that a buffer overflow or underflow cannot reach allocator metadata.
  Static pointers into metadata are kept in a sealed read-only area.
- Free list pointers are encoded with per-page keys so that free list corruption,
  through a heap block overflow or a use-after-free write, is detected with high probability.
- Double frees are detected: immediately when a block is freed twice in a row, and
  otherwise (with high probability) when the block would be allocated a second time,
  or when its page is freed. Heap block overflows into a free block are detected the same way.
- OS allocation addresses are randomized where possible, and detected metadata
  corruption aborts the process.
- Huge blocks (by default 4 MiB and larger) are followed by a guard page. Define
  `MI_SECURE_GUARD_MIN_SIZE=N` to set a custom minimal size. With \ref memory_tagging "MTE"
  and with `FULL`, all larger blocks (> 80 KiB)
  are followed by a guard page.
- Pinned memory, including large and huge OS pages, is neither allocated nor accepted
  as arena memory on platforms with guard pages.
- `MI_SECURE_ENV` is enabled by default.
- Addresses in error and warning messages are redacted to their low 16 bits
  (for example `0x...13c0`) so the output does not reveal the address space layout.
  Elevated processes always redact addresses.

With `CHECKED` (the default with `-DMI_MTE` or `-DMI_PAC`), the performance and
memory impact is still relatively small (usually less than 10%, but can be 2x slower):

- Free list pointers use a slightly stronger encoding. With
  \ref pointer_authentication "PAC", the encoding uses hardware keys.
- Pointers passed to mi_free() and related functions are validated. Pointers that do
  not originate from mimalloc are ignored, and interior pointers are adjusted to
  the start of their block.
- Free lists are initialized in random order, and allocation randomly chooses between
  extension and reuse within a page to make allocation order less predictable.

With `ON`, performance and memory usage are impacted further
(usually less than 25%, but can be 2 to 3x slower):

- Eight bytes of padding are added to each heap block to detect overflows when the
  block is freed, and to detect double frees.
- Some use-after-free accesses that modify the first word of a block are detected.
- The first 128 bytes of a block are zeroed on free.
- Free lists are randomized further.
- Reuse of freed blocks is delayed until one eighth of a page is free, and a random
  number of recently freed blocks is held back to make reclaiming a just-freed block harder.
- The library is built as `mimalloc-secure`.

The `FULL` mode additionally places a guard page at the end of each mimalloc page
(normally 64 KiB) and checks for byte-precise heap block overflows when freeing.
This mode is generally not recommended because it costs more time and memory, and
large heaps can reach the maximum VMA limit on Linux.

As always, evaluate with care as part of an overall security strategy as all of the above are mitigations but not guarantees.

\anchor memory_tagging

## Memory Tagging (MTE)

(__v3__ only, experimental)

On recent arm64 hardware with the memory tagging extension ([MTE]), build with
`-DMI_MTE=ON` to give heap blocks randomized memory tags. Memory can only be accessed
through a pointer with the matching tag. Adjacent blocks almost always receive
different tags, and freed blocks are retagged, causing most double-free and
use-after-free accesses to fault. Tags are chosen from 15 values, excluding the tags
of neighboring blocks. Blocks up to 512 KiB are tagged; larger blocks use a trailing
guard page because tagging takes time proportional to the block size.

Performance depends on the hardware and workload. On an M5, an MTE build is usually
within about 20% of a release build, but can be 2 to 3x slower.
`-DMI_MTE=ON` also enables \ref pointer_authentication "PAC" (`-DMI_PAC=ON`),
`-DMI_SECURE=CHECKED`, and `-DMI_SECURE_ENV=ON` by default.

_These combined options provide strong mitigation against common heap exploitation techniques._
As it is hardware assisted, this is stronger than `-DMI_SECURE=ON`.

`-DMI_MTE=ON` requires CPU and OS support at runtime and aborts at initialization
otherwise. On Linux, this also requires enabling tag checking for all threads.
`-DMI_MTE=PREFER` uses tagging when available and otherwise runs untagged, with
performance close to a regular release build.
`-DMI_MTE=ON` builds have an `-mte-pac` library suffix, for example `mimalloc-mte-pac.o`,
or `-mte` with `-DMI_PAC=OFF`.

- **macOS:** requires an Apple M5 or later with macOS 26+. Executables need the
  hardened-process entitlements; mimalloc tests are signed automatically:
  ```
  > cmake -DMI_MTE=ON ../.. && make -j
  > codesign -s - -f --entitlements ../../cmake/mte-entitlements.plist myprogram
  ```
- **Linux:** requires an arm64 kernel with MTE support; check with
  `grep mte /proc/cpuinfo`. Where environment policy permits it,
  `MIMALLOC_MTE=sync`, `async`, or `preferred` selects the checking mode
  (`sync` by default). Without MTE hardware, QEMU can be used for testing:
  `QEMU_CPU=max qemu-aarch64 ./myprogram`.
  Tag checking is enabled per thread and inherited by newly created threads, so
  mimalloc should initialize before other threads are created, as happens when
  dynamically linked or preloaded. Otherwise initialization reports a fatal error,
  or a warning with `PREFER`, because existing threads may remain untagged until
  they allocate and system calls with tagged pointers may fail in threads that
  never call mimalloc.
- **Android:** requires an MTE-capable device, such as a Pixel 8 or later, with
  Memory Tagging Extension enabled in Developer options. Build with the Android NDK:
  ```
  > cmake -DMI_MTE=ON -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake \
          -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-30 ../..
  ```
- **iOS** (experimental, untested): requires an A19 or later with iOS 26+ and the
  Enhanced Security capability enabling hardware memory tagging. Build with the iOS SDK:
  ```
  > cmake -DMI_MTE=ON -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=26.0 \
          -DMI_BUILD_SHARED=OFF -DMI_BUILD_OBJECT=OFF -DMI_BUILD_TESTS=OFF ../..
  ```
  Link `libmimalloc-mte-pac.a` into the app and use the hardened-process entitlements.

[MTE]: https://support.arm.com/documentation/108035/0100/How-does-MTE-work-

\anchor pointer_authentication

## Pointer Authentication (PAC)

(__v3__ only, experimental)

On arm64 hardware with pointer authentication ([PAC]), build with `-DMI_PAC=ON`.
Mimalloc uses secret hardware keys to sign pointers and validates them on access to
detect tampering. On an M5, the overhead is usually about 10%, but can be 1 to 2x slower.

This is most effective together with MTE, and it is enabled by default with `-DMI_MTE=ON`.
Without MTE, it is best combined with `-DMI_SECURE=ON` to get the most benefit.
Mimalloc signs:

- Free list links, so heap block overflows or use-after-free writes cannot forge
  links even when the per-page keys are known.
- Page map entries, thread-local theap pointers, and other root pointers that may
  reside adjacent to user memory.

Authentication failures abort the process. Like MTE, PAC enables `-DMI_SECURE=CHECKED` and
`-DMI_SECURE_ENV=ON` by default. `-DMI_PAC=ON` requires CPU and OS support at runtime
and aborts at initialization otherwise.
On other platforms, or with MSVC, `-DMI_PAC=WEAK` signs pointers using a random
software process key. An attacker who can read memory may recover that key, but it
still prevents forging pointers through blind overwrites.

PAC is part of Armv8.3-A and later. Supported examples include:

- Apple A12 and M1 or later processors, on macOS and iOS.
- Linux 5.0+ and Android on Arm Cortex-A710/X2 and later Armv9 cores, Arm Neoverse
  V1/V2/N2, AmpereOne, and Qualcomm Oryon. Check with `grep pacg /proc/cpuinfo`.

Older cores such as Cortex-A76/A78/X1, AWS Graviton2, Ampere Altra, and Raspberry Pi
4 and 5 do not support it.

[PAC]: https://developer.arm.com/documentation/102433/0200/Return-oriented-programming

\anchor pointer_capabilities

## Pointer Capabilities (CHERI)

(__v3__ only, experimental)

[CHERI] extends an architecture with capabilities: 128-bit pointers carrying
bounds, permissions, and an unforgeable validity tag. Integers cannot be turned
into valid pointers. Mimalloc supports the pure-capability ABI, bounding allocated
blocks and keeping internal metadata unreachable through user capabilities.
The default secure level is 3: `CHECKED` plus zeroing the first 128 bytes on free and
double-free detection. Unlike MTE, CHERI does not prevent use-after-free by itself;
that requires capability revocation.

CHERI is available on the Arm [Morello] research platform and some CHERI RISC-V
cores, such as the Codasip X730, running [CheriBSD]. For a native pure-capability
CheriBSD build, use `cmake ../.. && make -j`. Cross-compilation with CHERI LLVM
requires the pure-capability flags, for example:

- Morello: `-DCMAKE_C_FLAGS="-march=morello -mabi=purecap"`.
- CHERI-RISC-V: `-DCMAKE_C_FLAGS="-march=rv64imafdcxcheri -mabi=l64pc128d"`.

We thank ARM and [Ian Stark](https://homepages.inf.ed.ac.uk/stark/) for providing
a Morello system to test CHERI with mimalloc.

[CHERI]: https://www.cl.cam.ac.uk/research/security/ctsrd/cheri/
[Morello]: https://www.arm.com/architecture/cpu/morello
[CheriBSD]: https://www.cheribsd.org

*/

/*! \page tuning Getting the Best Performance

Consider the following build options (__v3__):

- `-DMI_OPT_ARCH=ON` (the default on arm64) enables architecture-specific
  optimizations: `-march=haswell -mavx2` on x64, `-march=armv8.1-a` on arm64,
  and `-march=rv64gcb_zacas` on RISC-V. These improve bit operations and atomic
  operations, but unsupported hardware or emulators may fail with an illegal instruction.
  Apple arm64 defaults to `-march=armv8.3-a`, supported on M1 and later, for efficient
  load-acquire instructions. RISC-V hardware supporting `zalasr` can use
  `-DMI_OPT_ARCH=rv64gcb_zacas_zalasr`.
- `-DMI_ALLOW_THP=OFF` can significantly reduce resident memory usage for some programs.
- `-DMI_ALLOW_THP=FULL` can significantly improve performance for some programs,
  but still respects an OS THP setting of `[never]`.
- `-DMI_FREE_IS_CHECKED=ON` checks pointers passed to mi_free(), at a small
  performance cost. This can be useful when overriding malloc/free process-wide.
  Alternatively, mi_cfree() always checks pointer validity.
  Pointer checking is always enabled at secure level `CHECKED` and higher.

In source code:

- Use mi_zalloc() for zero-initialized allocations.
- Use typed macros such as mi_malloc_tp(): they are safer and use mi_malloc_csize()
  internally.
- Use mi_malloc_csize() and mi_free_csize() when the size is a compile-time constant.
  These inline and select mi_malloc_small() or mi_free_small() where possible.
  The C++ `mimalloc-new-delete.h` sized overrides use these too.
  Use mi_free_csize_nonnull() when the pointer is known to be non-NULL.
- Use mi_malloc_small() when the requested size is at most `MI_SMALL_SIZE_MAX`
  (128 machine words, or 1 KiB on a 64-bit system).
  Use mi_free_small() for pointers returned by mi_malloc_small(), and
  mi_free_small_nonnull() when the pointer is known to be non-NULL.

For runtimes and compilers, such as Koka, Lean, or Rust, we can do slightly better still:

- If the allocation size is statically known, use mi_malloc_csize() and mi_free_csize()
  (or directly mi_malloc_small() and mi_free_small()).
- If the runtime already carries thread-local state, it can get the default theap for
  each thread up-front (mi_theap_get_default(), or mi_heap_get_theap() for a specific heap)
  and pass it directly to the bestest mi_theap_malloc() or mi_theap_malloc_small().
  This avoids repeatedly looking up the thread-local pointer and skips a NULL theap check.
  The benefit depends on the OS implementation of thread-local storage.
- `-DMI_OPT_FREE_SMALL=ON` (or `#define MI_OPT_FREE_SMALL 1`) may make it a bit faster
  if a program uses many small objects and frees them with a constant size
  (mi_free_csize() or mi_free_small()). This is not always the case, as the metadata
  of small pages then tends to use the same cache lines.

*/

/*! \page guarded Guarded Mode

_mimalloc_ can be built in guarded mode using `-DMI_GUARDED=ON` with CMake.
This is enabled by default in debug builds. Guarded mode places OS guard pages
behind selected allocations to catch buffer overflows as they occur.
On hardware supporting \ref memory_tagging "MTE", tagging can detect many such
overflows more efficiently.

This can be invaluable to catch buffer-overflow bugs in large programs. However, it also means that any object
allocated with a guard page takes at least 8 KiB memory for the guard page and its alignment. As such, allocating
a guard page for every allocation may be too expensive both in terms of memory, and in terms of performance with
many system calls. Therefore, there are various environment variables (and options) to tune this.
When environment options are restricted (see \ref security_environment "Secure Environment Options"), use mi_option_set() instead.

- `MIMALLOC_GUARDED_SAMPLE_RATE=N`: Set the sample rate to `N` (by default 0). This mode places a guard page
  behind a suitable object about every `N` requested bytes (per thread). Since the performance in guarded mode without placing
  guard pages is close to release mode, this can be used to enable guard pages even in production to catch latent
  buffer overflow bugs, for example with `16KiB` or higher for a small performance impact.
  Set the sample rate to `1` to guard every object, and to `0` to place no guard pages at all.

- `MIMALLOC_GUARDED_SAMPLE_SEED=N`: Start sampling at `N` (by default random). Can be used to reproduce a buffer
  overflow if needed.

- `MIMALLOC_GUARDED_MIN=N`, `MIMALLOC_GUARDED_MAX=N`: Minimal and maximal _rounded_ object sizes for which a guard
  page is considered (`0` and `1GiB` respectively). If you suspect a buffer overflow occurs with an object of size
  141, set the minimum and maximum to `148` and the sample rate to `1` to have all of those guarded.
*/

/*! \page profiling_guide Profiling

Profiling support is experimental and may still change. It is enabled by default,
including in release builds, and adds overhead only when activated.
The \ref profiling "profiling API" in `<mimalloc-profile.h>` supports both custom
profiling hooks, the built-in pprof-compatible profiler, and USDT probes for tracers like `bpftrace`.

## Programmatic Profiling

Explicit profiler APIs remain available in secure builds and when environment
activation is disabled. Build with profiling support (`-DMI_PROFILE=ON`), then
create a profiler, attach it, and start sampling:

```c
#include <mimalloc.h>
#include <mimalloc-profile.h>

int main(void) {
  mi_profiler_t* prof = mi_pprof_profiler_new(
      512 * 1024,    // sample roughly every 512 KiB
      "myprofile",   // output basename; protobuf format
      0, 0, 0);      // no automatic snapshots
  if (prof == NULL) return 1;

  if (!mi_profile(prof)) {
    mi_pprof_profiler_delete(prof);
    return 1;
  }
  mi_profiler_start(prof);

  // Run your workload here; join worker threads before cleanup.

  mi_profiler_stop(prof);
  mi_profiler_snapshot(prof);
  mi_profile_detach(prof);          // detach before deleting
  mi_pprof_profiler_delete(prof);
  return 0;
}
```

Stopping sampling does not detach the profiler: its `on_free` callback can still
run for sampled allocations. Detach it from all associated heaps and subprocesses,
and ensure no other thread can still invoke its callbacks before deleting it.
See \ref profiling for the complete API.

## Environment-based Profiling

The built-in profiler works with Google's [pprof](https://github.com/google/pprof)
tools. When both `MI_SECURE=0` and `MI_SECURE_ENV=0`, and the process is not elevated,
it can also be activated through the environment:

- `MIMALLOC_PROFILE=<basename>` activates profiling for the main subprocess and writes
  pprof-compatible `<basename>.<seq>.pb` files. A `.heap` or `.text` extension selects
  the text heap-profile format instead.
  For a basename of `profile`, view the results in a browser with
  `pprof -http=:8080 ./myprogram profile.*`.
- `MIMALLOC_PROFILE_ALLOC_INTERVAL=N` sets the approximate number of allocated bytes
  between automatic snapshots (default: `1GiB`; `0` disables).
- `MIMALLOC_PROFILE_INUSE_INTERVAL=N` takes a snapshot when in-use bytes grow by
  that amount (default: `0`, disabled).
- `MIMALLOC_PROFILE_TIME_INTERVAL=N` sets seconds between automatic snapshots,
  checked on allocation events (default: `0`, disabled).
- `MIMALLOC_PROFILE_SAMPLE_RATE=N` sets the average number of allocated bytes between
  samples, using a Poisson distribution (default: `512KiB`).

## USDT Profiling

On Linux (x64 and arm64), mimalloc also has USDT (user statically-defined tracing) probes on
sampled allocations. Sampling starts automatically once a tracer attaches to one of the probes
(and stops when it detaches), except in secure mode or in elevated (setuid/setgid) processes.
This allows external tools, like `bpftrace` or eBPF based profilers, to capture stack traces of
a running program with little overhead. There are two probes, where `weight` is the number of
bytes allocated since the previous sample (using the `MIMALLOC_PROFILE_SAMPLE_RATE`):

- `mimalloc:sample_alloc(ptr, size, weight)`: a sampled allocation.
- `mimalloc:sample_free(ptr, size, weight)`: a sampled allocation is freed.

For example (where `arg2` is the weight):
```
> sudo bpftrace -p <pid> -e 'usdt:/usr/lib/libmimalloc.so:mimalloc:sample_alloc { @[ustack] = sum(arg2); }'
```

The USDT profiler can also be attached (to the process or a specific heap) and started programmatically using mi_usdt_profiler_new(), which disables automatic activation.

*/

/*! \page tools Tools

Generally, we recommend using the standard allocator with memory tracking tools, but mimalloc
can also be built to support the [address sanitizer][asan] or the excellent [Valgrind] tool.
Moreover, it can be built to support Windows event tracing ([ETW]).
This has a small performance overhead but does allow detecting memory leaks and byte-precise
buffer overflows directly on final executables. See also the `test/test-wrong.c` file to test with various tools.
Select a tool with `-DMI_TRACK=ASAN|VALGRIND|ETW`.
The older `MI_TRACK_ASAN`, `MI_TRACK_VALGRIND`, and `MI_TRACK_ETW` options remain
accepted as deprecated aliases.

## Valgrind

To build with [valgrind] support, use the `MI_TRACK=VALGRIND` CMake option:

```
> cmake ../.. -DMI_TRACK=VALGRIND
```

This can also be combined with secure mode or debug mode.
You can then run your programs directly under valgrind:

```
> valgrind <myprogram>
```

If you rely on overriding `malloc`/`free` by mimalloc (instead of using the `mi_malloc`/`mi_free` API directly),
you also need to tell `valgrind` to not intercept those calls itself, and use:

```
> MIMALLOC_SHOW_STATS=1 valgrind  --soname-synonyms=somalloc=*mimalloc* -- <myprogram>
```

By setting the `MIMALLOC_SHOW_STATS` environment variable you can check that mimalloc is indeed
used and not the standard allocator. Even though the [Valgrind option][valgrind-soname]
is called `--soname-synonyms`, this also works when overriding with a static library or object file.
To dynamically override mimalloc using `LD_PRELOAD` together with `valgrind`, use:

```
> valgrind --trace-children=yes --soname-synonyms=somalloc=*mimalloc* /usr/bin/env LD_PRELOAD=/usr/lib/libmimalloc.so -- <myprogram>
```

See also the `test/test-wrong.c` file to test with `valgrind`.

Valgrind support is in its initial development -- please report any issues.

[Valgrind]: https://valgrind.org/
[valgrind-soname]: https://valgrind.org/docs/manual/manual-core.html#opt.soname-synonyms

## ASAN

To build with the address sanitizer, use the `-DMI_TRACK=ASAN` CMake option:

```
> cmake ../.. -DMI_TRACK=ASAN
```

This can also be combined with secure mode or debug mode.
You can then run your programs as:

```
> ASAN_OPTIONS=verbosity=1 <myprogram>
```

When you link a program with an address sanitizer build of mimalloc, you should
generally compile that program too with the address sanitizer enabled.
For example, assuming you build mimalloc in `out/debug`:

```
clang -g -o test-wrong -Iinclude test/test-wrong.c out/debug/libmimalloc-asan-debug.a -lpthread -fsanitize=address -fsanitize-recover=address
```

Since the address sanitizer redirects the standard allocation functions, on some platforms (macOSX for example)
it is required to compile mimalloc with `-DMI_OVERRIDE=OFF`.
Address sanitizer support is in its initial development -- please report any issues.

[asan]: https://github.com/google/sanitizers/wiki/AddressSanitizer

## ETW

Event tracing for Windows ([ETW]) provides a high performance way to capture all allocations through
mimalloc and analyze them later. To build with ETW support, use the `-DMI_TRACK=ETW` CMake option.

You can then capture an allocation trace using the Windows performance recorder (WPR), using the
`src/prim/windows/etw-mimalloc.wprp` profile. In an admin prompt, you can use:
```
> wpr -start src\prim\windows\etw-mimalloc.wprp -filemode
> <my_mimalloc_program>
> wpr -stop <my_mimalloc_program>.etl
```
and then open `<my_mimalloc_program>.etl` in the Windows Performance Analyzer (WPA), or
use a tool like [TraceControl] that is specialized for analyzing mimalloc traces.

[ETW]: https://learn.microsoft.com/en-us/windows-hardware/test/wpt/event-tracing-for-windows
[TraceControl]: https://github.com/xinglonghe/TraceControl

*/

