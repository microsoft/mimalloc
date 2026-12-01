#include "../../../include/mimalloc.h"
#include "../../../include/mimalloc-stats.h"

// Swift does not import the function-like macros for the zero initialized re-allocation,
// so we import the `_sized` entry points under the macro names instead.
#define mi_swift_name(n)  __attribute__((swift_name(n)))
#define mi_swift_old(n)   __attribute__((availability(swift, unavailable, message="use " n " instead")))

void* mi_rezalloc_sized(void* p, size_t oldsize, size_t newsize) mi_attr_noexcept mi_swift_name("mi_rezalloc(_:_:_:)");
void* mi_recalloc_sized(void* p, size_t oldcount, size_t newcount, size_t size) mi_attr_noexcept mi_swift_name("mi_recalloc(_:_:_:_:)");
void* mi_rezalloc_aligned_sized(void* p, size_t oldsize, size_t newsize, size_t alignment) mi_attr_noexcept mi_swift_name("mi_rezalloc_aligned(_:_:_:_:)");
void* mi_rezalloc_aligned_at_sized(void* p, size_t oldsize, size_t newsize, size_t alignment, size_t offset) mi_attr_noexcept mi_swift_name("mi_rezalloc_aligned_at(_:_:_:_:_:)");
void* mi_recalloc_aligned_sized(void* p, size_t oldcount, size_t newcount, size_t size, size_t alignment) mi_attr_noexcept mi_swift_name("mi_recalloc_aligned(_:_:_:_:_:)");
void* mi_recalloc_aligned_at_sized(void* p, size_t oldcount, size_t newcount, size_t size, size_t alignment, size_t offset) mi_attr_noexcept mi_swift_name("mi_recalloc_aligned_at(_:_:_:_:_:_:)");
void* mi_heap_rezalloc_sized(mi_heap_t* heap, void* p, size_t oldsize, size_t newsize) mi_attr_noexcept mi_swift_name("mi_heap_rezalloc(_:_:_:_:)");
void* mi_heap_recalloc_sized(mi_heap_t* heap, void* p, size_t oldcount, size_t newcount, size_t size) mi_attr_noexcept mi_swift_name("mi_heap_recalloc(_:_:_:_:_:)");
void* mi_heap_rezalloc_aligned_sized(mi_heap_t* heap, void* p, size_t oldsize, size_t newsize, size_t alignment) mi_attr_noexcept mi_swift_name("mi_heap_rezalloc_aligned(_:_:_:_:_:)");
void* mi_heap_rezalloc_aligned_at_sized(mi_heap_t* heap, void* p, size_t oldsize, size_t newsize, size_t alignment, size_t offset) mi_attr_noexcept mi_swift_name("mi_heap_rezalloc_aligned_at(_:_:_:_:_:_:)");
void* mi_heap_recalloc_aligned_sized(mi_heap_t* heap, void* p, size_t oldcount, size_t newcount, size_t size, size_t alignment) mi_attr_noexcept mi_swift_name("mi_heap_recalloc_aligned(_:_:_:_:_:_:)");
void* mi_heap_recalloc_aligned_at_sized(mi_heap_t* heap, void* p, size_t oldcount, size_t newcount, size_t size, size_t alignment, size_t offset) mi_attr_noexcept mi_swift_name("mi_heap_recalloc_aligned_at(_:_:_:_:_:_:_:)");
void* mi_theap_rezalloc_sized(mi_theap_t* theap, void* p, size_t oldsize, size_t newsize) mi_attr_noexcept mi_swift_name("mi_theap_rezalloc(_:_:_:_:)");
void* mi_theap_rezalloc_aligned_sized(mi_theap_t* theap, void* p, size_t oldsize, size_t newsize, size_t alignment) mi_attr_noexcept mi_swift_name("mi_theap_rezalloc_aligned(_:_:_:_:_:)");

// The deprecated signatures without the old size or count.
void* (mi_rezalloc)(void* p, size_t newsize) mi_attr_noexcept mi_swift_old("mi_rezalloc(p,oldsize,newsize)");
void* (mi_recalloc)(void* p, size_t newcount, size_t size) mi_attr_noexcept mi_swift_old("mi_recalloc(p,oldcount,newcount,size)");
void* (mi_rezalloc_aligned)(void* p, size_t newsize, size_t alignment) mi_attr_noexcept mi_swift_old("mi_rezalloc_aligned(p,oldsize,newsize,alignment)");
void* (mi_rezalloc_aligned_at)(void* p, size_t newsize, size_t alignment, size_t offset) mi_attr_noexcept mi_swift_old("mi_rezalloc_aligned_at(p,oldsize,newsize,alignment,offset)");
void* (mi_recalloc_aligned)(void* p, size_t newcount, size_t size, size_t alignment) mi_attr_noexcept mi_swift_old("mi_recalloc_aligned(p,oldcount,newcount,size,alignment)");
void* (mi_recalloc_aligned_at)(void* p, size_t newcount, size_t size, size_t alignment, size_t offset) mi_attr_noexcept mi_swift_old("mi_recalloc_aligned_at(p,oldcount,newcount,size,alignment,offset)");
void* (mi_heap_rezalloc)(mi_heap_t* heap, void* p, size_t newsize) mi_attr_noexcept mi_swift_old("mi_heap_rezalloc(heap,p,oldsize,newsize)");
void* (mi_heap_recalloc)(mi_heap_t* heap, void* p, size_t newcount, size_t size) mi_attr_noexcept mi_swift_old("mi_heap_recalloc(heap,p,oldcount,newcount,size)");
void* (mi_heap_rezalloc_aligned)(mi_heap_t* heap, void* p, size_t newsize, size_t alignment) mi_attr_noexcept mi_swift_old("mi_heap_rezalloc_aligned(heap,p,oldsize,newsize,alignment)");
void* (mi_heap_rezalloc_aligned_at)(mi_heap_t* heap, void* p, size_t newsize, size_t alignment, size_t offset) mi_attr_noexcept mi_swift_old("mi_heap_rezalloc_aligned_at(heap,p,oldsize,newsize,alignment,offset)");
void* (mi_heap_recalloc_aligned)(mi_heap_t* heap, void* p, size_t newcount, size_t size, size_t alignment) mi_attr_noexcept mi_swift_old("mi_heap_recalloc_aligned(heap,p,oldcount,newcount,size,alignment)");
void* (mi_heap_recalloc_aligned_at)(mi_heap_t* heap, void* p, size_t newcount, size_t size, size_t alignment, size_t offset) mi_attr_noexcept mi_swift_old("mi_heap_recalloc_aligned_at(heap,p,oldcount,newcount,size,alignment,offset)");
void* (mi_theap_rezalloc)(mi_theap_t* theap, void* p, size_t newsize) mi_attr_noexcept mi_swift_old("mi_theap_rezalloc(theap,p,oldsize,newsize)");
void* (mi_theap_rezalloc_aligned)(mi_theap_t* theap, void* p, size_t newsize, size_t alignment) mi_attr_noexcept mi_swift_old("mi_theap_rezalloc_aligned(theap,p,oldsize,newsize,alignment)");
