/* ----------------------------------------------------------------------------
Copyright (c) 2024-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

//! Raw bindings to the profiling API (`mimalloc-profile.h`).
//!
//! **Experimental**: this API is still evolving and may change in minor releases.
//! It is only available with the `profile` feature (which does not change the build).
//! See the C header for the documentation of each function.

use crate::{mi_heap_t, mi_subproc_id_t};
use core::ffi::c_void;

pub type mi_profiler_on_alloc_fun = unsafe extern "C" fn(
    profiler: *mut mi_profiler_t,
    profiler_data: *mut mi_profiler_sample_data_t,
    ptr: *mut c_void,
    requested_size: usize,
    bytes_sample_rate: usize,
    bytes_since_last_sample: u64,
    heap: *mut mi_heap_t,
) -> usize;
pub type mi_profiler_on_free_fun = unsafe extern "C" fn(
    profiler: *mut mi_profiler_t,
    profiler_data: *mut mi_profiler_sample_data_t,
    ptr: *mut c_void,
    heap: *mut mi_heap_t,
);
pub type mi_profiler_on_snapshot_fun = unsafe extern "C" fn(profiler: *mut mi_profiler_t);
pub type mi_profiler_on_page_fun = unsafe extern "C" fn(
    profiler: *mut mi_profiler_t,
    event: mi_on_page_event_t,
    page_full_size: usize,
    block_size: usize,
    page: *const mi_page_t,
    heap: *mut mi_heap_t,
) -> bool;

include!("profile_bindings.rs");
