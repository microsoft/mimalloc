/* ----------------------------------------------------------------------------
Copyright (c) 2018-2020 Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/
#pragma once
#ifndef MIMALLOC_NEW_DELETE_H
#define MIMALLOC_NEW_DELETE_H

// ----------------------------------------------------------------------------
// This header provides convenient overrides for the new and
// delete operations in C++.
//
// This header should be included in only one source file!
//
// On Windows, or when linking dynamically with mimalloc, these
// can be more performant than the standard new-delete operations.
// See <https://en.cppreference.com/w/cpp/memory/new/operator_new>
// ---------------------------------------------------------------------------
#if defined(__cplusplus)
  #include <new>
  #include "mimalloc.h"

  #if (mi_cplusplus >= 201103L)  // C++11
  #define mi_new_throw  noexcept(false)
  #else
  #define mi_new_throw  throw(std::bad_alloc)
  #endif

  #if defined(_MSC_VER) && defined(_Ret_notnull_) && defined(_Post_writable_byte_size_)
  // stay consistent with VCRT definitions
  #define mi_decl_new(n)          mi_decl_nodiscard mi_decl_restrict _Ret_notnull_ _Post_writable_byte_size_(n)
  #define mi_decl_new_nothrow(n)  mi_decl_nodiscard mi_decl_restrict _Ret_maybenull_ _Success_(return != NULL) _Post_writable_byte_size_(n)
  #else
  #define mi_decl_new(n)          mi_decl_nodiscard mi_decl_restrict
  #define mi_decl_new_nothrow(n)  mi_decl_nodiscard mi_decl_restrict
  #endif

  void operator delete(void* p) mi_attr_noexcept              { mi_free(p); };
  void operator delete[](void* p) mi_attr_noexcept            { mi_free(p); };

  void operator delete  (void* p, const std::nothrow_t&) mi_attr_noexcept { mi_free(p); }
  void operator delete[](void* p, const std::nothrow_t&) mi_attr_noexcept { mi_free(p); }

  #if defined(__STDCPP_DEFAULT_NEW_ALIGNMENT__) && (__STDCPP_DEFAULT_NEW_ALIGNMENT__ > MI_NEW_ALIGN)
  // compiled with a larger default `new` alignment than `mi_new` guarantees (e.g. `-faligned-new=32`)
  #define mi_new_default_align  __STDCPP_DEFAULT_NEW_ALIGNMENT__
  #endif

  #ifdef mi_new_default_align
  mi_decl_new(n) void* operator new(std::size_t n) mi_new_throw   { return mi_new_aligned(n, mi_new_default_align); }
  mi_decl_new(n) void* operator new[](std::size_t n) mi_new_throw { return mi_new_aligned(n, mi_new_default_align); }

  mi_decl_new_nothrow(n) void* operator new  (std::size_t n, const std::nothrow_t& tag) mi_attr_noexcept { (void)(tag); return mi_new_aligned_nothrow(n, mi_new_default_align); }
  mi_decl_new_nothrow(n) void* operator new[](std::size_t n, const std::nothrow_t& tag) mi_attr_noexcept { (void)(tag); return mi_new_aligned_nothrow(n, mi_new_default_align); }
  #else
  mi_decl_new(n) void* operator new(std::size_t n) mi_new_throw   { return mi_new(n); }
  mi_decl_new(n) void* operator new[](std::size_t n) mi_new_throw { return mi_new(n); }

  mi_decl_new_nothrow(n) void* operator new  (std::size_t n, const std::nothrow_t& tag) mi_attr_noexcept { (void)(tag); return mi_new_nothrow(n); }
  mi_decl_new_nothrow(n) void* operator new[](std::size_t n, const std::nothrow_t& tag) mi_attr_noexcept { (void)(tag); return mi_new_nothrow(n); }
  #endif

  #if (mi_cplusplus >= 201402L)  // c++14
  #ifdef mi_new_default_align
  void operator delete  (void* p, std::size_t n) mi_attr_noexcept { mi_free_sized_aligned(p, n, mi_new_default_align); };
  void operator delete[](void* p, std::size_t n) mi_attr_noexcept { mi_free_sized_aligned(p, n, mi_new_default_align); };
  #else
  void operator delete  (void* p, std::size_t n) mi_attr_noexcept { mi_free_sized(p,n); };
  void operator delete[](void* p, std::size_t n) mi_attr_noexcept { mi_free_sized(p,n); };
  #endif
  #endif

  #if (mi_cplusplus > 201402L && defined(__cpp_aligned_new))
  void operator delete  (void* p, std::align_val_t al) mi_attr_noexcept { mi_free_aligned(p, static_cast<size_t>(al)); }
  void operator delete[](void* p, std::align_val_t al) mi_attr_noexcept { mi_free_aligned(p, static_cast<size_t>(al)); }
  void operator delete  (void* p, std::size_t n, std::align_val_t al) mi_attr_noexcept { mi_free_sized_aligned(p, n, static_cast<size_t>(al)); };
  void operator delete[](void* p, std::size_t n, std::align_val_t al) mi_attr_noexcept { mi_free_sized_aligned(p, n, static_cast<size_t>(al)); };
  void operator delete  (void* p, std::align_val_t al, const std::nothrow_t&) mi_attr_noexcept { mi_free_aligned(p, static_cast<size_t>(al)); }
  void operator delete[](void* p, std::align_val_t al, const std::nothrow_t&) mi_attr_noexcept { mi_free_aligned(p, static_cast<size_t>(al)); }

  void* operator new  (std::size_t n, std::align_val_t al) mi_new_throw { return mi_new_aligned(n, static_cast<size_t>(al)); }
  void* operator new[](std::size_t n, std::align_val_t al) mi_new_throw { return mi_new_aligned(n, static_cast<size_t>(al)); }
  void* operator new  (std::size_t n, std::align_val_t al, const std::nothrow_t&) mi_attr_noexcept { return mi_new_aligned_nothrow(n, static_cast<size_t>(al)); }
  void* operator new[](std::size_t n, std::align_val_t al, const std::nothrow_t&) mi_attr_noexcept { return mi_new_aligned_nothrow(n, static_cast<size_t>(al)); }
  #endif
#endif

#endif // MIMALLOC_NEW_DELETE_H
