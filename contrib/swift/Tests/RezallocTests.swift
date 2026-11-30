import Cmimalloc
import Testing

@Test func rezallocTakesOldSize() {
    let p = mi_malloc(10)!.assumingMemoryBound(to: UInt8.self)
    p.update(repeating: 0xFF, count: 10)
    let q = mi_rezalloc(p, 10, 1000)!.assumingMemoryBound(to: UInt8.self)
    defer { mi_free(q) }
    #expect((0..<10).allSatisfy { q[$0] == 0xFF })
    #expect((10..<1000).allSatisfy { q[$0] == 0 })
}
