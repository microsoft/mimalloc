/* ----------------------------------------------------------------------------
Copyright (c) 2024-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/
#![cfg(feature = "profile")]

use core::ffi::c_void;
use core::ptr::null_mut;
use libmimalloc_sys::profile::*;
use libmimalloc_sys::*;
use std::sync::atomic::{AtomicUsize, Ordering::Relaxed};

// A profiler with user fields after the `mi_profiler_t`.
#[repr(C)]
struct Counter {
    profiler: mi_profiler_t,
    allocs: AtomicUsize,
    frees: AtomicUsize,
    mismatches: AtomicUsize,
}

unsafe fn counter<'a>(profiler: *mut mi_profiler_t) -> &'a Counter {
    &*(profiler as *const Counter)
}

unsafe extern "C" fn on_alloc(
    profiler: *mut mi_profiler_t,
    data: *mut mi_profiler_sample_data_t,
    ptr: *mut c_void,
    _requested_size: usize,
    _bytes_sample_rate: usize,
    _bytes_since_last_sample: u64,
    _heap: *mut mi_heap_t,
) -> usize {
    let c = counter(profiler);
    c.allocs.fetch_add(1, Relaxed);
    if (*data).user_data_size < c.profiler.sample_data_size {
        c.mismatches.fetch_add(1, Relaxed);
    }
    (*data).user_data[0] = ptr;
    0
}

unsafe extern "C" fn on_free(
    profiler: *mut mi_profiler_t,
    data: *mut mi_profiler_sample_data_t,
    ptr: *mut c_void,
    _heap: *mut mi_heap_t,
) {
    let c = counter(profiler);
    c.frees.fetch_add(1, Relaxed);
    if (*data).user_data[0] != ptr {
        c.mismatches.fetch_add(1, Relaxed);
    }
}

#[test]
fn profile_rate_1() {
    let c = Box::into_raw(Box::new(Counter {
        profiler: mi_profiler_t {
            version: MI_PROFILE_VERSION,
            name: b"rust-test\0".as_ptr().cast(),
            reserved: null_mut(),
            sample_data_size: core::mem::size_of::<*mut c_void>(),
            initial_sample_rate: 1,
            use_fixed_sample_rate: true,
            on_alloc: Some(on_alloc),
            on_free: Some(on_free),
            reserved1: null_mut(),
            on_snapshot: None,
            on_page: None,
            reserved3: null_mut(),
        },
        allocs: AtomicUsize::new(0),
        frees: AtomicUsize::new(0),
        mismatches: AtomicUsize::new(0),
    }));
    let prof = c.cast::<mi_profiler_t>();
    unsafe {
        let heap = mi_heap_new();
        assert!(!heap.is_null());
        assert!(mi_heap_profile(heap, prof));
        assert!(!mi_profiler_start(prof));
        // sampling starts lazily (checked periodically on the generic malloc path)
        for _ in 0..4096 {
            let p = mi_heap_malloc(heap, 1 << 20);
            assert!(!p.is_null());
            mi_free(p);
            if (*c).allocs.load(Relaxed) > 0 {
                break;
            }
        }
        assert!((*c).allocs.load(Relaxed) > 0);
        assert!(mi_profiler_stop(prof));
        assert!(mi_heap_profile_detach(heap, prof));
        mi_heap_delete(heap);
    }
    let c = unsafe { Box::from_raw(c) };
    assert_eq!(c.frees.load(Relaxed), c.allocs.load(Relaxed));
    assert_eq!(c.mismatches.load(Relaxed), 0);
}
