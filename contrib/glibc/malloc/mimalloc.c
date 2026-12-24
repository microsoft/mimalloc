/* ----------------------------------------------------------------------------
Copyright (c) 2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

/* Use mimalloc as the system allocator instead of ptmalloc (malloc.c).
   Enabled by setting `mimalloc-dir = <mimalloc source directory>` in the
   build's configparms file (see contrib/glibc/readme.md).  */

#include <malloc.h>
#include <execinfo.h>
#include <fcntl.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <ldsodefs.h>
#include <pthreadP.h>
#include <shlib-compat.h>
#include <malloc-internal.h>

/* `__environ` is only set by the libc constructor, but the dynamic
   linker can allocate before that; the environment follows `argv`.  */
static char **
mi_glibc_environ (void)
{
#ifdef SHARED
  if (__environ != NULL || _dl_argv == NULL) {
    return __environ;
  }
  char **p = _dl_argv;
  while (*p != NULL) {
    p++;
  }
  return p + 1;
#else
  return __environ;
#endif
}

/* There is no internal `time` on all targets.  */
static time_t
mi_glibc_time (time_t *t)
{
  struct timespec ts;
  time_t now = (__clock_gettime (CLOCK_REALTIME, &ts) == 0 ? ts.tv_sec : -1);
  if (t != NULL) {
    *t = now;
  }
  return now;
}

#define MI_BUILD_RELEASE        1
#define MI_MALLOC_OVERRIDE      1
#define MI_NO_CXX_NEW_HANDLER   1
#define MI_NO_OVERRIDE_CXX      1   /* C++ operators stay in libstdc++ */
#define MI_NO_PTHREAD_ATFORK    1   /* see the __malloc_fork_ hooks below */
#define MI_NO_PTHREAD_AUTO_KEY  1   /* see __malloc_arena_thread_freeres */
#define MI_REALLOC_ZERO_FREES   1   /* realloc (p, 0) frees p and returns NULL */
#define MI_ENVIRON              mi_glibc_environ ()
#define MI_ENV_PREFIX           "GLIBC"   /* options are GLIBC_MIMALLOC_<option> */
#ifndef SHARED
# define MI_HAS_EXECINFOH       0   /* static backtrace needs libgcc_eh */
#endif

/* Use the internal names to avoid PLT calls (and interposition).  */
#define access                  __access
#define backtrace               __backtrace
#define clock_gettime           __clock_gettime
#define close                   __close
#define getauxval               __getauxval
#define getegid                 __getegid
#define geteuid                 __geteuid
#define getgid                  __getgid
#define getrusage               __getrusage
#define getuid                  __getuid
#define madvise                 __madvise
#define mmap                    __mmap
#define mprotect                __mprotect
#define munmap                  __munmap
#define open                    __open
#define pathconf                __pathconf
#define prctl                   __prctl
#define read                    __read
#define realpath                __realpath
#define sleep                   __sleep
#define sysconf                 __sysconf
#define time                    mi_glibc_time
#define write                   __write
#define pthread_key_create      __pthread_key_create
#define pthread_key_delete      __pthread_key_delete
#define pthread_getspecific     __pthread_getspecific
#define pthread_setspecific     __pthread_setspecific
#define pthread_mutex_destroy   __pthread_mutex_destroy
#define pthread_mutex_init      __pthread_mutex_init
#define pthread_mutex_lock      __pthread_mutex_lock
#define pthread_mutex_trylock   __pthread_mutex_trylock
#define pthread_mutex_unlock    __pthread_mutex_unlock
#define clock()                 ((clock_t) -1)  /* fallback for clock_gettime only */

/* `cfree` is a compatibility symbol only.  */
#define cfree                   mi_glibc_cfree

#include "static.c"
#undef cfree

/* glibc hooks.  */
void
__ptmalloc_init (void)
{
  /* mimalloc initializes on first use.  */
}

void
__malloc_fork_lock_parent (void)
{
  _mi_fork_prepare ();
}

void
__malloc_fork_unlock_parent (void)
{
  _mi_fork_parent ();
}

void
__malloc_fork_unlock_child (void)
{
  _mi_fork_child ();
}

/* Called last at thread exit.  */
void
__malloc_arena_thread_freeres (void)
{
  mi_thread_done ();
}

/* Exported names that mimalloc does not define itself.  */
strong_alias (mallinfo, __libc_mallinfo)
strong_alias (mallopt, __libc_mallopt)

#if SHLIB_COMPAT (libc, GLIBC_2_0, GLIBC_2_26)
compat_symbol (libc, __libc_free, cfree, GLIBC_2_0);
#endif

#if SHLIB_COMPAT (libc, GLIBC_2_0, GLIBC_2_34)
void *
__glibc_morecore (ptrdiff_t increment)
{
  return NULL;
}
compat_symbol (libc, __glibc_morecore, __default_morecore, GLIBC_2_0);
#endif

#include "hooks.c"
