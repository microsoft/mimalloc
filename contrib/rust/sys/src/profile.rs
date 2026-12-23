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
use core::ffi::{c_char, c_int, c_void};

pub const MI_PROFILE_SAMPLE_DATA_MAX_SIZE: usize = 1024;
/// The `version` of a profiler must be equal to this (or it cannot be attached).
pub const MI_PROFILE_VERSION: usize = 2;

/// An (opaque) page of a heap.
#[repr(C)]
pub struct mi_page_t {
    _private: [u8; 0],
}

/// Profiler data stored with each sampled allocation (`user_data` can be longer than 1).
#[repr(C)]
pub struct mi_profiler_sample_data_t {
    pub user_data_size: usize,
    pub user_data: [*mut c_void; 1],
}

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

pub type mi_on_page_event_t = c_int;
pub const MI_ON_PAGE_RESERVE: mi_on_page_event_t = 0;
pub const MI_ON_PAGE_ACQUIRE: mi_on_page_event_t = 1;
pub const MI_ON_PAGE_RELEASE: mi_on_page_event_t = 2;

/// A profiler; it can be the first field of a larger `#[repr(C)]` struct with user fields.
#[repr(C)]
pub struct mi_profiler_t {
    pub version: usize,
    pub name: *const c_char,
    pub reserved: *mut c_void,
    pub sample_data_size: usize,
    pub initial_sample_rate: usize,
    pub use_fixed_sample_rate: bool,
    pub on_alloc: Option<mi_profiler_on_alloc_fun>,
    pub on_free: Option<mi_profiler_on_free_fun>,
    pub reserved1: *mut c_void,
    pub on_snapshot: Option<mi_profiler_on_snapshot_fun>,
    pub on_page: Option<mi_profiler_on_page_fun>,
    pub reserved3: *mut c_void,
}

extern "C" {
    pub fn mi_heap_profile(heap: *mut mi_heap_t, profiler: *mut mi_profiler_t) -> bool;
    pub fn mi_heap_profile_detach(heap: *mut mi_heap_t, profiler: *mut mi_profiler_t) -> bool;
    pub fn mi_heap_profile_disable(heap: *mut mi_heap_t);
    pub fn mi_subproc_profile(subproc_id: mi_subproc_id_t, profiler: *mut mi_profiler_t) -> bool;
    pub fn mi_subproc_profile_detach(
        subproc_id: mi_subproc_id_t,
        profiler: *mut mi_profiler_t,
    ) -> bool;
    pub fn mi_profile(profiler: *mut mi_profiler_t) -> bool;
    pub fn mi_profile_detach(profiler: *mut mi_profiler_t) -> bool;
    pub fn mi_profiler_start(profiler: *mut mi_profiler_t) -> bool;
    pub fn mi_profiler_stop(profiler: *mut mi_profiler_t) -> bool;
    pub fn mi_profiler_snapshot(profiler: *mut mi_profiler_t);

    // builtin pprof profiler
    pub fn mi_pprof_profiler_new(
        initial_threshold: usize,
        base_file_name: *const c_char,
        alloc_interval_size: usize,
        inuse_interval_size: usize,
        time_interval_secs: usize,
    ) -> *mut mi_profiler_t;
    pub fn mi_pprof_profiler_delete(profiler: *mut mi_profiler_t);

    // builtin USDT profiler (returns null if USDT probes are not supported)
    pub fn mi_usdt_profiler_new(sample_rate: usize) -> *mut mi_profiler_t;
    pub fn mi_usdt_profiler_delete(profiler: *mut mi_profiler_t);
}
