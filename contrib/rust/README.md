# Mimalloc for Rust

A drop-in global allocator wrapper around the [mimalloc](https://github.com/microsoft/mimalloc) allocator,
a general purpose, performance oriented allocator built by Microsoft.

The original crate was created and maintained from 2019 to 2026 by [Octavian](https://github.com/octavonce) at
[purpleprotocol](https://github.com/purpleprotocol/mimalloc_rust).

## Usage

Add the dependency to your `Cargo.toml`:

```toml
[dependencies]
mimalloc = "3"
```

and use it as the global allocator:

```rust
use mimalloc::MiMalloc;

#[global_allocator]
static GLOBAL: MiMalloc = MiMalloc;
```

That is all: every allocation in your program (including `std`) now goes through mimalloc.

To use the basic security mitigations as well, enable a feature:

```toml
[dependencies]
mimalloc = { version = "3", features = ["secure_basic"] }
```

This adds guard pages, randomization, encoded free lists, and double-free detection.
Read more about the security levels [here](https://github.com/microsoft/mimalloc#secure-mode).


## Performance tips

- Enable LTO so that allocations in other crates (and std) are inlined with a statically
  known size and alignment (instead of going through the `__rust_alloc` shim):
  ```toml
  [profile.release]
  lto = "thin"
  ```
- Optimize mimalloc in debug builds too (the C library is compiled as part of `libmimalloc-sys`):
  ```toml
  [profile.dev.package.libmimalloc-sys]
  opt-level = 3
  ```
- Use the `opt_arch` feature (or `-C target-cpu=native`) for architecture specific optimizations.
- Cross-language LTO can inline the allocation fast paths into Rust code: build with
  clang (matching the LLVM version of `rustc`) using `CC=clang CFLAGS=-flto=thin` and
  `RUSTFLAGS=-Clinker-plugin-lto` (see the `rustc` [linker-plugin-lto](https://doc.rust-lang.org/rustc/linker-plugin-lto.html) documentation).


## Options

### Build features

| Feature             | Description |
|---------------------|-------------|
| `secure`            | Full security mitigations (as `-DMI_SECURE=ON`) |
| `secure_basic`      | Basic security mitigations: guard pages, randomization, encoded free lists, double free detection (as `-DMI_SECURE=BASIC`) |
| `secure_checked`    | `secure_basic` plus `mi_free` validates pointers and randomized free lists (as `-DMI_SECURE=CHECKED`) |
| `override`          | Also override `malloc`, `free`, etc. in the final binary |
| `debug`             | Build mimalloc with assertions and internal checks |
| `debug_in_debug`    | As `debug`, but only when `debug_assertions` are on |
| `local_dynamic_tls` | Use the local-dynamic TLS model (for dynamically loaded libraries) |
| `no_thp`            | Disable transparent huge pages by default on Linux |
| `opt_arch`          | Architecture specific optimizations (as `-DMI_OPT_ARCH=ON`) |
| `mte`               | Memory tagging; requires MTE support at runtime (aarch64 Linux, Android, and Apple only, where macOS also needs the MTE entitlement; as `-DMI_MTE=ON`, which also enables `secure_checked` and PAC unless `MIMALLOC_DEFINES="MI_PAC=0"`) |
| `pac`               | Sign internal pointers with pointer authentication; requires PAC support at runtime (aarch64 Linux, Android, and Apple only; as `-DMI_PAC=ON`) |
| `profile`           | Experimental: expose the raw profiling API (`mimalloc-profile.h`) as `sys::profile`; it may change in minor releases (does not change the build) |
| `nightly`           | `Allocator` support on nightly compilers before Rust 1.100 (`mimalloc` only) |
| `win_direct_tls`    | Advanced: use only the direct TLS slots on Windows; this only works if the program uses less than 64 TLS slots in total (as `-DMI_WIN_DIRECT_TLS=ON`) |

All features except `nightly` and `profile` are build options of the C library in `libmimalloc-sys`
(and all are forwarded by `mimalloc`). The `mte` feature already includes `secure_checked` and `pac`.
If several `secure*` features are enabled, the highest level is used.

Architecture optimizations are also enabled automatically if the Rust target features
already imply them (e.g. `-C target-cpu=native`).

Features can be enabled per target, e.g. to only override `malloc` on Linux:

```toml
[target.'cfg(target_os = "linux")'.dependencies]
mimalloc = { version = "3", features = ["override"] }
```

Other build options can be passed as C defines in the `MIMALLOC_DEFINES` environment
variable (separated by spaces or commas); these take precedence over the defines set by features.
For example: `MIMALLOC_DEFINES="MI_DEBUG=3 MI_SKIP_COLLECT_ON_EXIT=1" cargo build`.

On 32-bit arm and riscv Linux, `libatomic` is linked; set `MIMALLOC_ATOMIC_LIB` to link
another library instead (e.g. `atomic_ops` or `clang_rt.builtins-arm`), or to an empty value to link none.


### Runtime options

mimalloc reads its runtime options from `MIMALLOC_*` environment variables (see the
[environment options](https://github.com/microsoft/mimalloc#environment-options)), for example:

```sh
MIMALLOC_SHOW_STATS=1 cargo run --release     # print statistics at exit
MIMALLOC_VERBOSE=1 cargo run --release        # print verbose messages and statistics
```

Options can also be set from code (preferably at the start of `main`):

```rust
use mimalloc::sys;

mimalloc::option_set(sys::mi_option_purge_delay, 100);   // purge unused memory after 100ms
mimalloc::option_set_enabled(sys::mi_option_show_stats, true);
```

## Programming with mimalloc

As usual for Rust FFI bindings, the bindings are split into two crates:

- `libmimalloc-sys`: builds and links the C library and has the raw C API.
- `mimalloc`: the global allocator, heaps, and safe helpers (with the raw API re-exported as `mimalloc::sys`).

The `mimalloc` crate provides:

- `MiMalloc`: the global allocator (with fast paths for small and sized allocations).
- `Heap`: first-class heaps that can be shared between threads; dropping a heap
  keeps its live blocks valid (`Heap::destroy` frees them all at once).
- `Arena`: reserve memory for heaps that only allocate in it (see [Arenas](#arenas)).
- `sys`: the raw C API (`mimalloc.h`, and the experimental `mimalloc-profile.h` as `sys::profile` with the `profile` feature).
- Both `MiMalloc` and `&Heap` implement `core::alloc::Allocator` on Rust 1.100+
  (or on an older nightly with the `nightly` feature). For speed, `allocate` returns the
  requested size instead of the full usable size; to use the full capacity, request
  `good_size(n)` bytes upfront, or use `MiMallocExcess` that returns the full usable size.
- Helpers such as `collect`, `option_set`, `stats_print` and `stats_json`.

### Statistics

```rust
mimalloc::stats_print();                     // print to stderr
if let Some(json) = mimalloc::stats_json() {
    println!("{json}");
}
mimalloc::collect(true);                     // return unused memory to the OS
```

### Heaps

A `Heap` can be used as an allocator for collections. Its blocks can be freed from any
thread, and dropping the heap migrates any live blocks to the main heap:

```rust
use mimalloc::Heap;

let heap = Heap::new();
let mut v = Vec::new_in(&heap);
v.push(42);
let b = Box::new_in([0u8; 64], &heap);
```

When all blocks of a heap are no longer needed, `Heap::destroy` (unsafe) frees them all at once,
without dropping each of them individually.

### Arenas

An arena is a large area of memory that heaps allocate from. A heap created with
`Heap::new_in_arena` only allocates in its arena, and returns null when the arena is full.

```rust
use mimalloc::{Arena, Heap, ReserveOptions};

let options = ReserveOptions { exclusive: true, ..ReserveOptions::default() };
let arena = Arena::reserve_from_os(64 << 20, options).unwrap();
let heap = Heap::new_in_arena(arena);
```

- `Arena::reserve_from_os` reserves fresh OS memory; `Arena::from_static_memory` uses memory
  that lives forever (such as a leaked `Box`); `Arena::from_external_memory` (unsafe) uses any
  other memory.
  They return `None` if the arena cannot be created.
- An `exclusive` arena keeps all other heaps out; otherwise any heap can use it as well.
- Arenas cannot be removed, so they live until the process exits.
- Arenas need at least `Arena::min_size()` bytes (32 MiB on 64-bit), and their start is
  aligned to `Arena::min_alignment()` (256 MiB on 64-bit, or 64 KiB with the `secure` or `secure_checked` feature),
  so memory at an unaligned address needs `max(min_size, min_alignment) + min_alignment` bytes.

## Migrating from mimalloc 0.1

Version 3 of the `mimalloc` and `libmimalloc-sys` crates is maintained in the mimalloc repository
and succeeds the 0.1 versions from [mimalloc_rust](https://github.com/purpleprotocol/mimalloc_rust).
Using `MiMalloc` as the global allocator works as before. Other changes:

- Update `mimalloc` and `libmimalloc-sys` together: both link the C library, so a 0.1 and a
  3 version cannot be used in the same build.
- mimalloc v3 is always used: the `v2` feature is ignored (use `mimalloc = "0.1"` for v2).
  The `extended` and `arena` features are ignored as well, as the full API is always available.
- `MiMalloc::stats_json()` is now `mimalloc::stats_json()`, which returns an `Option<MiString>`
  (that dereferences to a `str`).
- In `libmimalloc-sys`:
  - `mi_rezalloc` and `mi_recalloc` (and their `heap` and `aligned` variants) take the old size
    (or count) of the block as an extra argument after the pointer.
  - The callback types (like `mi_output_fun`) are plain function types, and the functions take
    an `Option` of them.
  - `mi_is_in_heap_region` is deprecated in favor of `mi_any_heap_contains`.
  - Other deprecated functions are not bound: use `mi_any_heap_contains` instead of
    `mi_check_owned`, `mi_stats_print_out` (or `mi_heap_stats_print_out`) instead of
    `mi_stats_print` and `mi_thread_stats_print_out`, and the `mi_option_allow_large_os_pages` and
    `mi_option_disallow_os_alloc` options instead of `mi_option_large_os_pages` and
    `mi_option_limit_os_alloc`.


<!--
## Building and publishing

The C sources are found by `libmimalloc-sys` in the following order:
1. The `MIMALLOC_SRC_DIR` environment variable.
2. A vendored `mimalloc/` directory next to `sys/Cargo.toml` (with `include/`, `src/`, and `LICENSE`).
3. The enclosing repository (`../../..` from `sys/`).

To use a release directly from the repository, use a git dependency:

```toml
[dependencies]
mimalloc = { git = "https://github.com/microsoft/mimalloc", tag = "v3.7.3" }
```

For a local checkout of this repository, use a path dependency:

```toml
[dependencies]
mimalloc = { path = ".../mimalloc/contrib/rust" }
```

To publish the crates, use `bin/rust-release.sh` (after tagging the release). This stages the
crates with the C sources vendored into `sys/mimalloc/`, packages them, tests the packaged crates and
uses them in a small program, runs `cargo semver-checks` against the latest version on crates.io,
and shows how to try out the packaged crates in another project and the commands to publish them.
The `mimalloc` crate depends on the exact version of `libmimalloc-sys` as its fast paths depend
on internal entry points such as `mi_wmalloc_small` and `MI_SMALL_SIZE_MAX`.

## Testing

```sh
cargo test --workspace --features profile
cargo test --release --features secure
cargo test --features debug,override
cargo +nightly test --features nightly
```

The tests also run as `test-rust` with `ctest` in a CMake build (if `cargo` is found),
using features that match the CMake configuration.

The raw `libmimalloc-sys` bindings are generated from the C headers and checked in, so
normal builds and cross-compilation do not require bindgen or libclang. After changing
an exported C declaration, install bindgen 0.73.2 and run this from the repository root:

```sh
bin/rust-bindgen.sh
```

Use `bin/rust-bindgen.sh --check` in CI to verify that the checked-in bindings match
the public headers.

## Custom environment prefix

When multiple instances of mimalloc are loaded in the same process, the runtime options of
this instance can be isolated by building with a custom prefix: options are then read as
`<PREFIX>_MIMALLOC_<option>` (and plain `MIMALLOC_<option>` variables are ignored).
Set the prefix with the `MIMALLOC_ENV_PREFIX` environment variable when building
(an identifier of at most 16 characters):

```sh
MIMALLOC_ENV_PREFIX=MYAPP cargo build
MYAPP_MIMALLOC_VERBOSE=1 cargo run
```

or, to use it for every build of a project, in `.cargo/config.toml`:

```toml
[env]
MIMALLOC_ENV_PREFIX = "MYAPP"
```

-->
