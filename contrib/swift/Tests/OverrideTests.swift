import Cmimalloc
import Testing

#if canImport(Darwin)
    import Darwin
#elseif canImport(Glibc)
    import Glibc
#elseif canImport(Musl)
    import Musl
#endif

final class Box {}

// Sanitizers replace malloc themselves, so contrib/swift/mimalloc.c leaves the override off under them.
#if Override && !os(Windows)
    let overrides = dlsym(dlopen(nil, RTLD_NOW), "__asan_init") == nil && dlsym(dlopen(nil, RTLD_NOW), "__tsan_init") == nil
#else
    let overrides = false
#endif

@Test func mallocAndSwiftObjectsFollowOverride() {
    let box = Box()
    let block = malloc(100)!
    defer { free(block) }
    #expect(mi_is_in_heap_region(block) == overrides)
    #expect(mi_is_in_heap_region(Unmanaged.passUnretained(box).toOpaque()) == overrides)
    withExtendedLifetime(box) {}
}
