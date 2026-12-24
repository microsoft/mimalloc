# Using mimalloc as the glibc allocator

There are two ways to make mimalloc the default allocator of every program on a
glibc based Linux system:

1. Preload `libmimalloc.so` in every program using `/etc/ld.so.preload`.
   This needs no glibc changes.
2. Build mimalloc into glibc's `libc.so` (and `libc.a`), replacing ptmalloc.
   This also covers statically linked programs and libraries loaded with `RTLD_DEEPBIND`,
   but requires a patched glibc build. The files in the `malloc` directory implement this.

## Option 1: preloading with `/etc/ld.so.preload`

Build mimalloc as a shared library and list it in `/etc/ld.so.preload`:

```sh
# in the mimalloc sources
mkdir -p out/release && cd out/release
cmake ../.. -DCMAKE_BUILD_TYPE=Release
make mimalloc
sudo cp libmimalloc.so.3.7 /usr/local/lib/
LD_PRELOAD=/usr/local/lib/libmimalloc.so.3.7 MIMALLOC_VERBOSE=1 /bin/bash -c "echo ok"   # test first
echo /usr/local/lib/libmimalloc.so.3.7 | sudo tee -a /etc/ld.so.preload
```

- Every dynamically linked program started afterwards uses mimalloc, including setuid
  programs (unlike `LD_PRELOAD`). Programs that are already running keep using ptmalloc
  until they are restarted.
- glibc's internal allocations (in `fopen`, `strdup`, etc.) and the dynamic loader
  (after startup) use mimalloc as well, as they call `malloc` through the PLT.
- One build works for all glibc versions (build against the oldest glibc you need to support).
- mimalloc options can be set with `MIMALLOC_<option>` environment variables;
  these are ignored in setuid processes.
- If the library cannot be loaded, the dynamic loader prints an error for every
  program but continues with ptmalloc.

Limitations:

- Statically linked programs are not covered.
- Libraries loaded with `RTLD_DEEPBIND` bind to glibc's ptmalloc; passing pointers
  between the two allocators can crash.
- `realloc(p,0)` returns a minimal block instead of freeing `p`; configure with
  `-DCMAKE_C_FLAGS=-DMI_REALLOC_ZERO_FREES=1` to use the glibc semantics.
- To get checks similar to ptmalloc's, configure with `-DMI_SECURE=BASIC`.
  Most of the differences with ptmalloc listed for option 2 apply here as well.

## Option 2: building mimalloc into glibc

The files in this directory build mimalloc directly into glibc's `libc.so` (and `libc.a`),
replacing ptmalloc. Every program then uses mimalloc, including the dynamic
loader's early allocations, without preloading or relinking.

- `malloc/mimalloc.c`: glue that includes mimalloc's `src/static.c` and
  implements glibc's internal malloc hooks (fork, thread exit, compatibility symbols).
- `malloc/Makefile.patch`: if `mimalloc-dir` is set, compile `mimalloc.c`
  instead of ptmalloc's `malloc.c`. Only the malloc API stays global; all other
  mimalloc symbols are made local so they don't pollute the libc namespace.

No other glibc files are changed. Tested with glibc 2.43 development
(`04e750e7`, Jan 2026) on aarch64 Linux.

### Building

```sh
# in the glibc source tree
cp <mimalloc>/contrib/glibc/malloc/mimalloc.c malloc/
git apply <mimalloc>/contrib/glibc/malloc/Makefile.patch

mkdir ../build && cd ../build
../glibc/configure --prefix=/usr
echo "mimalloc-dir = <mimalloc>" > configparms
make -j8
make check-abi       # the ABI is unchanged
./testrun.sh /bin/bash -c "echo ok"
```

Here `<mimalloc>` is the absolute path of the mimalloc sources. The build
uses the mimalloc sources directly, so a mimalloc change only requires removing
`malloc/mimalloc.o*` in the build directory and running `make` again.
Use `make install DESTDIR=<sysroot>` to install into a sandbox root.

Other mimalloc build options can be added in `configparms` as well. For example,
to build with `MI_SECURE=1` (see below):

```sh
echo "CPPFLAGS-mimalloc.c += -DMI_SECURE=1" >> configparms
```

mimalloc options can be set with `GLIBC_MIMALLOC_<option>` environment variables
(e.g. `GLIBC_MIMALLOC_VERBOSE=1`), so they don't affect programs that
bundle their own mimalloc.

### Differences with ptmalloc

- `mallopt(M_TRIM_THRESHOLD, value)` with a negative value disables purging
  of unused memory (`purge_delay=-1`), and with 0 purges immediately (`purge_delay=0`).
  Other `mallopt` parameters and the `glibc.malloc.*` tunables are accepted but ignored.
- `malloc_stats` prints mimalloc statistics.
- `mallinfo`/`mallinfo2` and `malloc_info` report the committed memory and the bytes
  in use. The in-use bytes are exact for the calling thread, but can lag a bit for other threads.
- `libc_malloc_debug.so` (`MALLOC_CHECK_`, `mcheck`, `mtrace` via
  `MALLOC_TRACE`) is not supported as it inspects ptmalloc chunk headers.
- mimalloc reserves address space up front, so an `RLIMIT_AS` lowered at runtime
  may not cause later allocations to fail.
- `realloc(p,0)` frees `p` and returns `NULL` as with ptmalloc
  (using `MI_REALLOC_ZERO_FREES`).
- By default mimalloc is built without security mitigations. Building with `MI_SECURE=1` comes
  closest to ptmalloc's default checks: guard pages around the metadata, encoded
  free lists, and detection of an immediate double free on `free` (other double
  frees are detected on allocation or when a page is freed). Unlike ptmalloc, a double
  free does not abort: it is ignored, and reported with `GLIBC_MIMALLOC_SHOW_ERRORS=1`.
  Corrupted metadata does abort.

### Expected test failures

Compared to an unpatched build of the same sources and configuration, `make check`
has the following additional failures (including the `-malloc-hugetlb1/2`,
`-malloc-largetcache`, `-mcheck`, `-malloc-check`, and `-threaded-main/worker`
variants), 53 in total.
These failures do not indicate bugs in mimalloc. They come from tests that check
ptmalloc's internal data structures and behavior, which mimalloc does not share.
The other malloc tests pass.

- Tests of ptmalloc internals:
  - tcache: `malloc/tst-tcfree1`, `-tcfree2`, `-tcfree4`, `tst-malloc-tcache-leak`, `tst-memalign-2`, `tst-memalign-3`.
    These expect ptmalloc's per-thread cache: for example that a freed block is
    returned by the next allocation of the same size, or specific tcache counts.
    mimalloc reuses memory differently (with free lists sharded per page).
  - pointer mangling: `malloc/tst-safe-linking`. This test corrupts ptmalloc's
    mangled free-list pointers and expects ptmalloc to detect it.
    mimalloc's free lists have a different layout (and are only encoded in secure or debug builds).
  - heap corruption detection: `malloc/tst-malloc-backtrace`. This test overwrites
    the ptmalloc chunk header in front of a freed block and expects an abort.
    mimalloc blocks have no header, so the write goes unnoticed.
  - `malloc_stats` output format: `malloc/tst-malloc-stats-cancellation` looks for
    ptmalloc-specific text (`max mmap bytes`) in the output.
  - named arena mappings: `elf/tst-decorate-maps` expects ptmalloc's arena
    mappings to be named in `/proc/self/maps`.
- Tests that use `libc_malloc_debug.so` (mtrace or mcheck): `malloc/tst-dynarray`,
  `-dynarray-fail`, `-dynarray-mem`, `-dynarray-fail-mem`, `malloc/tst-realloc-mcheck`,
  `stdio-common/tst-getline`, `tst-getline-mem`.
  This debug library interposes on malloc and reads ptmalloc chunk headers
  (for example in its `malloc_usable_size`), so it reports wrong sizes on top of mimalloc.
- `RLIMIT_AS` lowered at runtime: `libio/tst-asprintf-null` lowers the address-space
  limit to 10 MiB after startup and expects a 20 MB allocation to fail. mimalloc has
  already reserved its address space, so it can still commit that memory and the
  allocation succeeds.

On aarch64, `misc/tst-sme-clone` and `misc/tst-sme-fork` fail intermittently
(about one run in ten) on both builds; they are unrelated to the allocator.
