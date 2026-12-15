/* ----------------------------------------------------------------------------
Copyright (c) 2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

// Check the bindings against the C headers they are built from.

use core::ffi::c_void;
use libmimalloc_sys::*;
use std::collections::HashMap;
use std::mem::{align_of, size_of, MaybeUninit};

const SOURCES: [&str; 4] = [
    include_str!("../src/lib.rs"),
    include_str!("../src/bindings.rs"),
    include_str!("../src/profile.rs"),
    include_str!("../src/profile_bindings.rs"),
];
const HEADERS: [&str; 3] = ["mimalloc.h", "mimalloc-stats.h", "mimalloc-profile.h"];

fn c_int(value: &str) -> Option<i64> {
    value
        .trim()
        .trim_matches(&['(', ')'][..])
        .trim_end_matches(['u', 'U', 'l', 'L'])
        .parse()
        .ok()
}

fn is_ident(c: char) -> bool {
    c.is_ascii_alphanumeric() || c == '_'
}

fn strip_comments(src: &str) -> String {
    let mut out = String::new();
    let mut rest = src;
    while let Some(i) = rest.find('/') {
        out.push_str(&rest[..i]);
        rest = &rest[i..];
        if rest.starts_with("//") {
            rest = &rest[rest.find('\n').unwrap_or(rest.len())..];
        } else if rest.starts_with("/*") {
            rest = rest.split_once("*/").map_or("", |(_, r)| r);
            out.push(' ');
        } else {
            out.push('/');
            rest = &rest[1..];
        }
    }
    out + rest
}

fn headers() -> String {
    let dir = std::path::Path::new(env!("RUST_MIMALLOC_INCLUDE_DIR"));
    HEADERS
        .iter()
        .map(|h| strip_comments(&std::fs::read_to_string(dir.join(h)).unwrap()))
        .collect()
}

// The `#define` and `enum` integer constants in the headers.
fn c_consts(hdr: &str) -> HashMap<&str, i64> {
    let mut map = HashMap::new();
    for line in hdr.lines() {
        if let Some(def) = line.trim().strip_prefix("#define ") {
            let mut parts = def.split_whitespace();
            if let (Some(name), Some(value)) = (parts.next(), parts.next()) {
                let value = value.trim();
                if let Some(v) = c_int(value).or_else(|| map.get(value).copied()) {
                    map.insert(name, v);
                }
            }
        }
    }
    for item in hdr.split("enum ").skip(1) {
        let body = match item.split_once('{') {
            Some((head, rest)) if !head.contains(';') => rest.split('}').next().unwrap(),
            _ => continue,
        };
        let mut next = 0;
        for entry in body.split(',').map(str::trim).filter(|e| !e.is_empty()) {
            let (name, value) = match entry.split_once('=') {
                Some((name, value)) => {
                    let value = value.trim();
                    (
                        name.trim(),
                        c_int(value).or_else(|| map.get(value).copied()),
                    )
                }
                None => (entry, Some(next)),
            };
            if let Some(v) = value {
                map.insert(name, v);
                next = v + 1;
            }
        }
    }
    map
}

// The names of the functions declared with `mi_decl_export` in the headers.
fn c_exports(hdr: &str) -> Vec<String> {
    hdr.split([';', '{', '}'])
        .map(|decl| {
            // skip preprocessor lines (as these are not `;` terminated)
            let lines = decl.lines().filter(|l| !l.trim_start().starts_with('#'));
            lines.collect::<Vec<_>>().join(" ")
        })
        .filter(|decl| decl.contains("mi_decl_export"))
        .filter_map(|decl| {
            let head = decl.split('(').next()?.trim_end();
            let start = head.rfind(|c| !is_ident(c)).map_or(0, |i| i + 1);
            Some(head[start..].to_string())
        })
        .collect()
}

// The `pub const` integer literals in the bindings.
fn rust_consts() -> Vec<(&'static str, i64)> {
    SOURCES
        .iter()
        .flat_map(|src| src.lines())
        .filter_map(|line| {
            let (name, rest) = line.trim().strip_prefix("pub const ")?.split_once(':')?;
            let value = rest.split_once('=')?.1.trim().trim_end_matches(';');
            Some((name, value.parse().ok()?))
        })
        .collect()
}

// The (link) names of the `pub fn` declarations in the bindings.
fn rust_fns() -> Vec<&'static str> {
    let mut fns = Vec::new();
    let mut link_name = None;
    for line in SOURCES.iter().flat_map(|src| src.lines()).map(str::trim) {
        if let Some(name) = line.strip_prefix("#[link_name = \"") {
            link_name = name.split('"').next();
        } else if let Some(decl) = line.strip_prefix("pub fn ") {
            fns.push(
                link_name
                    .take()
                    .unwrap_or_else(|| decl.split('(').next().unwrap()),
            );
        }
    }
    fns
}

fn assert_none(errors: Vec<String>) {
    assert!(errors.is_empty(), "{}", errors.join("\n"));
}

#[test]
fn constants_match_headers() {
    let hdr = headers();
    let c = c_consts(&hdr);
    assert_none(
        rust_consts()
            .into_iter()
            .filter(|(name, value)| c.get(name) != Some(value))
            .map(|(name, value)| format!("{name} = {value}, but in C: {:?}", c.get(name)))
            .collect(),
    );
}

#[test]
fn version_matches_crate() {
    let v = MI_MALLOC_VERSION;
    let crate_version = [
        env!("CARGO_PKG_VERSION_MAJOR"),
        env!("CARGO_PKG_VERSION_MINOR"),
        env!("CARGO_PKG_VERSION_PATCH"),
    ];
    let c_version = format!("{}.{}.{}", v / 10000, v / 100 % 100, v % 100);
    assert_eq!(crate_version.join("."), c_version);
}

#[test]
fn options_are_bound() {
    let hdr = headers();
    let rust = rust_consts();
    let mut missing: Vec<String> = c_consts(&hdr)
        .keys()
        .filter(|name| name.starts_with("mi_option_") && !name.starts_with("mi_option_deprecated_"))
        .filter(|name| !rust.iter().any(|(n, _)| n == *name))
        .map(|name| format!("{name} is not bound"))
        .collect();
    missing.sort();
    assert_none(missing);
}

#[test]
fn functions_are_declared() {
    let hdr = headers();
    let exports = c_exports(&hdr);
    let rust = rust_fns();
    let exported = |name: &str| exports.iter().any(|e| e == name);
    assert!(exported("mi_malloc") && exported("mi_heap_profile"));
    assert_none(
        rust.iter()
            .filter(|name| !exported(name))
            .map(|name| format!("{name} is not declared in the C headers"))
            .collect(),
    );
    let mut missing: Vec<String> = exports
        .iter()
        .filter(|name| !name.is_empty())
        .filter(|name| !rust.iter().any(|bound| bound == &name.as_str()))
        .map(|name| format!("{name} is not bound in Rust"))
        .collect();
    missing.sort();
    missing.dedup();
    assert_none(missing);
}

fn empty_stats() -> mi_stats_t {
    let mut stats = MaybeUninit::<mi_stats_t>::zeroed();
    unsafe {
        (*stats.as_mut_ptr()).size = size_of::<mi_stats_t>();
        (*stats.as_mut_ptr()).version = MI_STAT_VERSION as usize;
    }
    unsafe { stats.assume_init() }
}

#[test]
fn generated_scalar_and_opaque_layouts() {
    assert_eq!(size_of::<mi_option_t>(), size_of::<core::ffi::c_int>());
    assert_eq!(align_of::<mi_option_t>(), align_of::<core::ffi::c_int>());
    assert_eq!(
        size_of::<mi_subproc_id_t>(),
        size_of::<*mut core::ffi::c_void>()
    );
    assert_eq!(
        size_of::<mi_arena_id_t>(),
        size_of::<*mut core::ffi::c_void>()
    );
    assert_eq!(MI_SMALL_SIZE_MAX, MI_SMALL_WSIZE_MAX * size_of::<usize>());
    assert_eq!(size_of::<mi_stat_count_t>(), 3 * size_of::<i64>());
    assert_eq!(align_of::<mi_stat_count_t>(), align_of::<i64>());
    assert_eq!(size_of::<mi_stat_counter_t>(), size_of::<i64>());
    assert_eq!(MI_BIN_HUGE, MI_BIN_SINGLETON);
    assert_eq!(MI_CBIN_COUNT as usize, 6);
    assert_eq!(unsafe { mi_subproc_current() }, unsafe {
        mi_subproc_main()
    });
}

#[test]
fn generated_stats_layout_is_accepted_by_c() {
    let mut process = empty_stats();
    assert!(unsafe { mi_stats_get(&mut process) });
    assert_eq!(process.size, size_of::<mi_stats_t>());
    assert_eq!(process.version, MI_STAT_VERSION as usize);
    assert_eq!(process.malloc_bins.len(), MI_BIN_SINGLETON as usize + 1);
    assert_eq!(process.page_bins.len(), MI_BIN_SINGLETON as usize + 1);
    assert_eq!(process.chunk_bins.len(), MI_CBIN_COUNT as usize);

    unsafe {
        let heap = mi_heap_new();
        assert!(!heap.is_null());
        let block = mi_heap_malloc(heap, 257);
        assert!(!block.is_null());

        let mut heap_stats = empty_stats();
        assert!(mi_heap_stats_get(heap, &mut heap_stats));
        assert_eq!(heap_stats.size, size_of::<mi_stats_t>());
        assert_eq!(heap_stats.version, MI_STAT_VERSION as usize);
        assert!(heap_stats.allocated.current >= 0);

        mi_free(block);
        mi_heap_destroy(heap);
    }
}

#[test]
fn heap_area_layout() {
    #[derive(Default)]
    struct Visit {
        used: usize,
        blocks: Vec<usize>,
        errors: Vec<String>,
    }
    unsafe extern "C" fn visitor(
        _heap: *const mi_heap_t,
        area: *const mi_heap_area_t,
        block: *mut c_void,
        block_size: usize,
        arg: *mut c_void,
    ) -> bool {
        let v = &mut *(arg as *mut Visit);
        let a = &*area;
        let start = a.blocks as usize;
        if block.is_null() {
            v.used += a.used;
            if a.blocks.is_null()
                || a.block_size < 64
                || a.full_block_size < a.block_size
                || a.committed > a.reserved
                || !a.reserved1.is_null()
            {
                v.errors.push(format!("invalid area: {a:?}"));
            }
        } else {
            v.blocks.push(block as usize);
            let b = block as usize;
            if block_size != a.block_size || b < start || b >= start + a.reserved {
                v.errors.push(format!("invalid block {b:#x} in area {a:?}"));
            }
        }
        true
    }

    unsafe {
        let heap = mi_heap_new();
        let mut ptrs: Vec<usize> = (0..10).map(|_| mi_heap_malloc(heap, 64) as usize).collect();
        let mut v = Visit::default();
        assert!(mi_heap_visit_blocks(
            heap,
            true,
            Some(visitor),
            &mut v as *mut Visit as *mut c_void
        ));
        mi_heap_destroy(heap);
        assert_none(v.errors);
        assert_eq!(v.used, ptrs.len());
        ptrs.sort_unstable();
        v.blocks.sort_unstable();
        assert_eq!(v.blocks, ptrs);
    }
}
