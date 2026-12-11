# libmimalloc-sys

Raw bindings to the [mimalloc](https://github.com/microsoft/mimalloc) C API (`mimalloc.h`).
This crate builds and links the C library; use the [`mimalloc`](https://crates.io/crates/mimalloc)
crate for the global allocator, heaps, and safe helpers.

With the `profile` feature, the raw profiling API (`mimalloc-profile.h`) is available as
`libmimalloc_sys::profile`. This API is experimental and may change in minor releases.

See the [`mimalloc`](https://crates.io/crates/mimalloc) readme for the features, build options,
and how the C sources are located.
