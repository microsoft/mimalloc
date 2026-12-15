/* ----------------------------------------------------------------------------
Copyright (c) 2018-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

//! Raw bindings to the mimalloc C API (`mimalloc.h` and `mimalloc-stats.h`).
//!
//! See the C header for the documentation of each function. This crate builds and
//! links the mimalloc C library; see the `mimalloc` crate for the global allocator.
//! The experimental profiling API (`mimalloc-profile.h`) is in [`profile`] (with the `profile` feature).
#![no_std]
#![allow(non_camel_case_types, non_upper_case_globals)]

use core::ffi::{c_char, c_int, c_ulonglong, c_void};

#[cfg(not(windows))]
pub type wchar_t = c_int;
#[cfg(windows)]
pub type wchar_t = u16;

pub type mi_deferred_free_fun =
    unsafe extern "C" fn(force: bool, heartbeat: c_ulonglong, arg: *mut c_void);
pub type mi_output_fun = unsafe extern "C" fn(msg: *const c_char, arg: *mut c_void);
pub type mi_error_fun = unsafe extern "C" fn(err: c_int, arg: *mut c_void);
pub type mi_block_visit_fun = unsafe extern "C" fn(
    heap: *const mi_heap_t,
    area: *const mi_heap_area_t,
    block: *mut c_void,
    block_size: usize,
    arg: *mut c_void,
) -> bool;
pub type mi_heap_visit_fun = unsafe extern "C" fn(heap: *mut mi_heap_t, arg: *mut c_void) -> bool;
pub type mi_commit_fun_t = unsafe extern "C" fn(
    commit: bool,
    start: *mut c_void,
    size: usize,
    is_zero: *mut bool,
    user_arg: *mut c_void,
) -> bool;

include!("bindings.rs");

pub const MI_SMALL_SIZE_MAX: usize = MI_SMALL_WSIZE_MAX * core::mem::size_of::<usize>();

extern "C" {
    #[deprecated(note = "use `mi_free_sized`")]
    pub fn mi_free_size(p: *mut c_void, size: usize);
    #[deprecated(note = "use `mi_free_sized_aligned`")]
    pub fn mi_free_size_aligned(p: *mut c_void, size: usize, alignment: usize);
    #[deprecated(note = "use `mi_any_heap_contains`")]
    pub fn mi_is_in_heap_region(p: *const c_void) -> bool;

    #[link_name = "mi_rezalloc_sized"]
    pub fn mi_rezalloc(p: *mut c_void, oldsize: usize, newsize: usize) -> *mut c_void;
    #[link_name = "mi_recalloc_sized"]
    pub fn mi_recalloc(
        p: *mut c_void,
        oldcount: usize,
        newcount: usize,
        size: usize,
    ) -> *mut c_void;
    #[link_name = "mi_rezalloc_aligned_sized"]
    pub fn mi_rezalloc_aligned(
        p: *mut c_void,
        oldsize: usize,
        newsize: usize,
        alignment: usize,
    ) -> *mut c_void;
    #[link_name = "mi_rezalloc_aligned_at_sized"]
    pub fn mi_rezalloc_aligned_at(
        p: *mut c_void,
        oldsize: usize,
        newsize: usize,
        alignment: usize,
        offset: usize,
    ) -> *mut c_void;
    #[link_name = "mi_recalloc_aligned_sized"]
    pub fn mi_recalloc_aligned(
        p: *mut c_void,
        oldcount: usize,
        newcount: usize,
        size: usize,
        alignment: usize,
    ) -> *mut c_void;
    #[link_name = "mi_recalloc_aligned_at_sized"]
    pub fn mi_recalloc_aligned_at(
        p: *mut c_void,
        oldcount: usize,
        newcount: usize,
        size: usize,
        alignment: usize,
        offset: usize,
    ) -> *mut c_void;
    #[link_name = "mi_heap_rezalloc_sized"]
    pub fn mi_heap_rezalloc(
        heap: *mut mi_heap_t,
        p: *mut c_void,
        oldsize: usize,
        newsize: usize,
    ) -> *mut c_void;
    #[link_name = "mi_heap_recalloc_sized"]
    pub fn mi_heap_recalloc(
        heap: *mut mi_heap_t,
        p: *mut c_void,
        oldcount: usize,
        newcount: usize,
        size: usize,
    ) -> *mut c_void;
    #[link_name = "mi_heap_rezalloc_aligned_sized"]
    pub fn mi_heap_rezalloc_aligned(
        heap: *mut mi_heap_t,
        p: *mut c_void,
        oldsize: usize,
        newsize: usize,
        alignment: usize,
    ) -> *mut c_void;
    #[link_name = "mi_heap_rezalloc_aligned_at_sized"]
    pub fn mi_heap_rezalloc_aligned_at(
        heap: *mut mi_heap_t,
        p: *mut c_void,
        oldsize: usize,
        newsize: usize,
        alignment: usize,
        offset: usize,
    ) -> *mut c_void;
    #[link_name = "mi_heap_recalloc_aligned_sized"]
    pub fn mi_heap_recalloc_aligned(
        heap: *mut mi_heap_t,
        p: *mut c_void,
        oldcount: usize,
        newcount: usize,
        size: usize,
        alignment: usize,
    ) -> *mut c_void;
    #[link_name = "mi_heap_recalloc_aligned_at_sized"]
    pub fn mi_heap_recalloc_aligned_at(
        heap: *mut mi_heap_t,
        p: *mut c_void,
        oldcount: usize,
        newcount: usize,
        size: usize,
        alignment: usize,
        offset: usize,
    ) -> *mut c_void;
    #[link_name = "mi_theap_rezalloc_sized"]
    pub fn mi_theap_rezalloc(
        theap: *mut mi_theap_t,
        p: *mut c_void,
        oldsize: usize,
        newsize: usize,
    ) -> *mut c_void;
    #[link_name = "mi_theap_rezalloc_aligned_sized"]
    pub fn mi_theap_rezalloc_aligned(
        theap: *mut mi_theap_t,
        p: *mut c_void,
        oldsize: usize,
        newsize: usize,
        alignment: usize,
    ) -> *mut c_void;
}

#[cfg(feature = "profile")]
pub mod profile;

// Keep the malloc overrides when linking statically.
#[cfg(feature = "override")]
#[used]
static OVERRIDE: unsafe extern "C" fn(usize) -> *mut c_void = mi_malloc;
