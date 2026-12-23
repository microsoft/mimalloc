# Performance

Last update: 2026-10-01.\
(note: this is essentially the evaluation section of an
upcoming report on mimalloc v3, coming soon)

We tested _mimalloc_ with 11 other allocators over a diverse set of 28 benchmarks, ranging
from various real world programs to synthetic benchmarks that see how the allocator behaves
under more extreme circumstances. The benchmark suite, called [_mimalloc-bench_](https://github.com/daanx/mimalloc-bench), is open
source and available on GitHub (we used commit `ce2df0bc`, Sep 2026).
We show the performance and memory usage of the different allocators across the benchmarks on an 8-channel 512 GiB (170 GiB/s),
2-socket, 36-core Intel Xeon Gold 6140X system, and also on an [Apple M5 Max](#apple-m5-max).


## Allocators

We tested mimalloc with 11 other common allocators.
The first 6 allocators are all "industrial strength" allocators that are widely used in practice.

- __mi__: The mimalloc allocator \[[1](#ref-1), [2](#ref-2)], using version v3.5.4 (Sep 2026). We also test a secure
  version of mimalloc as __smi__ which uses the techniques described in [secure mode](readme.md#secure-mode).
- __tc__: The [_tcmalloc_](https://github.com/gperftools/gperftools) allocator \[[3](#ref-3), [4](#ref-4)] which comes as part of the
  Google performance tools. This is the open source gperftools-2.18 (Jan 2026) (and not Google's fork \[[5](#ref-5)]).
- __je__: The [_jemalloc_](https://github.com/jemalloc/jemalloc) allocator \[[6](#ref-6), [7](#ref-7), [8](#ref-8)]
  is developed at Facebook and widely used in
  practice, for example in FreeBSD and Firefox. Using version v5.4.0 (Sep 2026).
- __tbb__: The Intel TBB allocator that comes with the [Thread Building Blocks](https://github.com/uxlfoundation/oneTBB) (TBB) library
  \[[9](#ref-9), [10](#ref-10)]. Using v2023.1.0 (Jul 2026).
- __lp__: The [_libpas_](https://github.com/WebKit/WebKit/tree/main/Source/bmalloc/libpas) allocator which is used in WebKit.
  Using commit `a4de8693` (Sep 2026).
- __rp__: The compact [_rpmalloc_](https://github.com/mjansson/rpmalloc) allocator developed by Mattias Jansson
  at Rampant Pixels, used by Haiku OS. Using version tag v2.0.1 (Jul 2026).

The next 3 allocators are:

- __hd__: The legendary [_Hoard_](https://github.com/emeryberger/Hoard) allocator by Berger et al. \[[11](#ref-11)]. This is one of the first multi-thread scalable
  allocators. Using commit `26a0e7c` (Jul 2026).
- __mng__: The MUSL [next generation allocator](https://github.com/richfelker/mallocng-draft), using commit `2ed5881` (Jun 2020). Designed
  for simplicity and minimal memory usage.
- __sys__: The default system allocator. Here we use the glibc allocator (which is based on
  Gloger's [_ptmalloc2_](http://www.malloc.de/en/), which is itself a multithreaded adaptation of Doug Lea's
  malloc \[[12](#ref-12)]): on Linux Ubuntu 22.04 we use v2.35, while on Ubuntu 24.04
  we use v2.39. On macOS, we use the OS [_xzone_](https://github.com/apple-oss-distributions/libmalloc/tree/libmalloc-812.100.31/src/xzone_malloc)
  system allocator for macOS 26.6.2 (which is itself partly based on mimalloc v2).

The final 3 allocators are all security focused allocators that will generally not perform
as well, but they include various security mitigations:

- __scudo__: The [_Scudo_](https://llvm.org/docs/ScudoHardenedAllocator.html) hardened allocator is an allocator designed to provide
  strong security guarantees and used by Fuchsia and Android. Using commit `44c4c02` (Sep 2026).
- __hm__: The [_Hardened Malloc_](https://github.com/GrapheneOS/hardened_malloc) allocator is a security-focused allocator used by GrapheneOS.
  Using version v14 (Feb 2026).
- __smi__: Mimalloc, but compiled with `-DMI_SECURE=ON` for additional security mitigations. Using version v3.5.4 (Sep 2026).

All allocators use `LD_PRELOAD` on Linux, and `DYLD_INSERT_LIBRARIES` on macOS to override the default allocator
uniformly. The wall-clock elapsed time and peak resident memory (rss) are measured with the `time` program over 10 runs;
the worst 3 scores are discarded and we use the median of the remaining 7 runs. Performance is reported
relative to mimalloc, e.g. a time of 1.5&times; means that the program took 1.5&times; longer than mimalloc.
Benchmarks with an asterisk (*) indicate that they use a derived time based on some other
measure (usually operations per second). On Linux we disable THP to compare allocators consistently.

In the legend, we also calculate an overall _score_: per benchmark we take the
best remaining median time, and those within a 1% threshold form a group; the first group gets 10 points, the
next 9 points, down to 0. The final score is the percentage of the maximum possible
score over all benchmarks. For RSS we only score if the baseline has an RSS of at least 10 MiB
(as some allocators, like _tcmalloc_, always allocate ~8 MiB at minimum, skewing the results for
small workloads, like _mleak10_ for example).


## Benchmarks

The first two rows (1 and 2) are real world benchmarks and consist of:

- __cfrac__: By [Dave Barrett](https://github.com/daanx/mimalloc-bench/tree/master/bench/cfrac), implementation of continued fraction factorization which uses many
  small short-lived allocations -- exactly the workload we are targeting for Koka and Lean.
- __leanN__: The [Lean](https://github.com/leanprover/lean) compiler \[[13](#ref-13)], version 3.4.1, compiling its own standard
  library concurrently using N threads. This is a workload with intensive allocation.
- __linux__: Compiling the Linux kernel v6.5.1 concurrently using a minimal configuration.
- __rocksdb__: Running RocksDB v10.10.1, a key-value store developed by Facebook,
  and writing 1 million database records.
- __lua__: Building the Lua interpreter v5.4.7 from source (concurrently).
- __redis__: Running the redis 6.2.7 server on 1 million requests pushing 10 new list elements and
  then requesting the head 10 elements. Measures the requests handled per second.
- __espresso__: A programmable logic array analyzer, described by Grunwald, Zorn, and Henderson \[[14](#ref-14)] in the context of cache aware memory allocation.
- __barnes__: A hierarchical n-body particle solver \[[15](#ref-15)] which uses relatively
  few allocations compared to _cfrac_ and _espresso_. Simulates the gravitational forces between 163840 particles.
- __gs__: Running Ghostscript v10.7.1, to render a large postscript file.

The next three rows (3 to 5) are allocator stress tests designed to simulate specific allocation patterns.
All benchmarks ending with `N` are designed to run on `N` cores, while a benchmark ending
`1` runs on a single core.

- __alloc-test__(1/N): A modern allocator test developed by
  [OLogN Technologies AG](http://ithare.com/testing-memory-allocators-ptmalloc2-tcmalloc-hoard-jemalloc-while-trying-to-simulate-real-world-loads/).
  Simulates intensive allocation workloads with a Pareto size distribution. The _alloc-testN_
  benchmark runs on N cores doing 100 million allocations per thread with objects up to 1KiB in
  size. The test is designed such that when an allocator scales linearly, it will perform identically
  on _alloc-test1_ and _alloc-testN_.
- __glibc__(1/N): A benchmark used to test the performance of the GNU C Library's memory allocator
  under various allocation patterns.
- __sh6benchN__: By [MicroQuill](http://www.microquill.com) as part of SmartHeap. Stress test where some of the objects
  are freed in a usual last-allocated, first-freed (LIFO) order, but others are freed in reverse
  order.
- __sh8benchN__: By [MicroQuill](http://www.microquill.com) as part of SmartHeap. Stress test for multi-threaded allocation (with N threads)
  where, just as in _larsonN_, some objects are freed by other threads, and
  some objects freed in reverse (as in _sh6bench_).
- __xmalloc-testN__: By Lever and Boreham \[[16](#ref-16)]. We use the updated version
  from the [SuperMalloc](https://github.com/kuszmaul/SuperMalloc) repository \[[17](#ref-17)]. This is a more extreme version of the
  _larsonN_ benchmark with 100 purely allocating threads, and 100 purely deallocating threads
  with objects of various sizes migrating between them. This asymmetric producer/consumer
  pattern is usually difficult to handle by allocators with thread-local caches.
- __malloc-large__: Allocates various large blocks between 5 and 25 MiB with up to 20 live at any time.
  Designed by Leonid Stolyarov ([#447](https://github.com/microsoft/mimalloc/issues/447)).
- __mstressN__: This workload performs many allocations and re-allocations, and migrates objects between
  threads (as in _larsonN_). However, it also creates and destroys the N worker threads a few times keeping some objects alive beyond
  the life time of the allocating thread. We observed this behavior in many larger server applications.
- __rptestN__: A [benchmark](https://github.com/mjansson/rpmalloc-benchmark) by Mattias Jansson originally designed for testing _rpmalloc_.
  It aims to simulate realistic allocation patterns over multiple threads.
- __larsonN__: By Larson and Krishnan \[[18](#ref-18)]. Simulates a server workload using 100 separate
  threads which each allocate and free many objects but leave some objects to be freed.
  Larson and Krishnan observe this behavior (which they call _bleeding_) in actual
  server applications, and the benchmark simulates this.
- __larsonN-sized__: Same as _larsonN_ but using the sized delete operation for deallocation.

The final 2 rows (6 and 7) are micro-benchmarks that test for specific low-level allocator behaviors, such as
cache-line contention and memory leaks.

- __mleak__(10/100): This is a test that creates threads that allocate a small long lived
  object and then terminates those threads in a loop. Some allocators can "leak" a lot of memory doing this.
- __cache-trash__(1/N): Designed by Berger et al. \[[11](#ref-11)]. This tests for active false sharing of cache lines where
  each thread allocates one small object, writes a number of times and frees it.
- __cache-scratch__(1/N): Designed by Berger et al. \[[11](#ref-11)]. This tests for passive false sharing of cache lines:
  first some small objects are allocated and given to each thread; the threads free that object and allocate
  immediately another one, and access that repeatedly.
  If an allocator allocates objects from different threads close to each other this will lead to
  cache-line contention.
- __rbstress__(1/N): A Ruby [allocator benchmark](https://github.com/SamSaffron/allocator_bench) by Sam Saffron.
  This mixes short-lived strings with retained, long-lived strings. It repeatedly discards temporary batches while keeping
  retained objects alive, exercising allocation, garbage collection, and memory fragmentation.

We want to highlight that the given benchmarks come from other sources and are not
written by the mimalloc developers except for _mstressN_ and _mleak_ (and, ironically,
those are exactly the benchmarks where mimalloc does generally the worst
compared to other allocators :-)).


## Systems

We ran the full test suite of 3300+ runs (over the 28 benchmarks and 12 allocators,
with 10 samples each) on two different systems:

- The figures below show the performance
  and memory usage of the different allocators across the benchmarks on a
  8-channel 512 GiB (170 GiB/s), 36-core (2 sockets) Intel Xeon Gold 6140X system,
  running Linux Ubuntu 24.04.
  This is quite representative of a typical high-performance server setup.
- The [Apple M5 Max](#apple-m5-max) figures
  show the results on a 32 GiB (460 GiB/s), 18-core Apple M5 Max (arm64). This
  is perhaps the most forward looking test for future hardware having high memory
  bandwidth, a weak memory model, a mix of 6 super-cores and 12 performance cores,
  128 byte cache-lines, and 16 KiB OS memory pages.

For our purposes, we focus on the first Intel system as it is the most
typical. The results on the M5 Max are quite similar, except the performance difference
is perhaps more pronounced, showing that mimalloc fits well with a modern
weak-memory-model architecture.

<img width="90%" src="doc/bench-2026/bench-x64-time.svg"/>

_Relative run time against mimalloc (red bar) on a 512 GiB (16&times;32GiB, 170 GiB/s), 36-core 2-socket Intel Xeon 6140X,
running Ubuntu 24.04, gcc 13.3.0, and glibc 2.39 (sys).
Tested on 2026-09-22 with 3360 total runs over 28 benchmarks and 12 allocators with 0 failing runs._


## Discussion

Let's first look at the last two rows (6 & 7) of the run time figure, which
are micro benchmarks testing for difficult allocation patterns. Note that the graph
shows mimalloc first (in red), followed by the other allocators all relative to mimalloc.
We can see that in rows 6 and 7, everyone does great. Now, the reader might feel the inclusion of
these benchmarks is not particularly informative. However, they represent
significant progress. In an earlier comparison \[[1](#ref-1)], many allocators
(_jemalloc_, _tcmalloc_, _rpmalloc_, and _sys_) did significantly worse on _cache-scratchN_
for example (being over 6&times; slower than mimalloc).
We like to believe that
the open source release of [mimalloc-bench](https://github.com/daanx/mimalloc-bench) may have led
to further improvements in various other allocators as it is much easier to catch
these situations now. Crundal \[[19](#ref-19)] describes implementation changes made to _tcmalloc_ to reduce active false sharing.

The first two rows of the figure show various "real world"
applications. Again good news! -- we can see that nowadays, all modern allocators
perform quite well and are very close in performance[^musl].
Another interesting point is how well the secure version of mimalloc
(_smi_) performs on real-world workloads, usually being within 15% of mimalloc.

The _linux_ benchmark is a bit surprising as _rp_ and _sys_ seem about 7% faster than mimalloc.
However, we found that most of this is due to per-process startup cost. The most prominent is a script
`mkcapflags.sh` that forks ~1800 subshells executing commands that do little allocation (like `wc` or `bin/true`).
If we "fix" the linux benchmark to only override the allocator for compiler and binutil commands,
mimalloc is about ~1% faster than _sys_ (and similar to _rp_).

[^musl]: The exception is the MUSL allocator
    but of course that is expected given its design choices for simplicity and minimal
    memory usage.

The next three rows of the figure show more challenging concurrent
allocation benchmarks. Here we can see that the careful design of mimalloc starts
to pay off. In particular, by avoiding contention and using bounded complexity in its
internal algorithms, mimalloc has predictable performance without suddenly degrading under
complex workloads. These benchmarks also show that one needs to do well on all aspects;
for example for _mstressN_, _tcmalloc_ is 1.26&times; slower, and _jemalloc_ is 1.76&times;
slower, but on _sh6benchN_ above it the roles are reversed where _tcmalloc_ is 2.33&times;
slower and _jemalloc_ only 1.22&times; slower.

These benchmarks also highlight situations
where some allocators can become extremely inefficient under certain workloads; we see
for example that _tcmalloc_ is 489&times; slower than mimalloc on _xmalloc-testN_ (while
_jemalloc_ beats mimalloc by 6%). This is a difficult benchmark but also not atypical for
server workloads where some threads may allocate, say, incoming request structures that are
consumed by other threads. But on _malloc-large_ the roles are reversed again, with _tcmalloc_
being within 2% of mimalloc while _jemalloc_ is now 5&times; slower.
The results in row 3 to 5 are not just due to concurrency; _glibc1_ is single-threaded
but besides _tcmalloc_ (1.06&times; slower), all other allocators perform significantly worse.

Overall, mimalloc demonstrates competitive performance across a wide range of benchmarks, particularly
in concurrent allocation scenarios.


## RSS Discussion

<img width="90%" src="doc/bench-2026/bench-x64-rss.svg"/>

_Relative RSS against mimalloc (red bar) on a 36-core Intel Xeon 6140X._

The figure above shows the peak resident set size (RSS) for the different
allocators. These results should be interpreted with care though. Generally, a lower
RSS is good but it is especially important for larger workloads and for long-running (server) applications where
we want to avoid slow growth.
These benchmarks do not test this though and consist of short lived workloads. As such, we
mostly want to look if there is no excessive difference in memory use.

Generally, for the application rows 1 & 2, we can see that all allocators have similar peak RSS,
with no excessive differences in memory use. The difference is more pronounced for
_espresso_ but note that we use only 4 MiB for mimalloc for example so it does not matter
much. In particular, _tcmalloc_ looks at first glance bad in row 6, but then we see that
the benchmark only uses 2 MiB and _tcmalloc_ always tends to allocate around 8 MiB at minimum.
For larger workloads _tcmalloc_ again allocates about the same as others.

There is one benchmark where mimalloc does quite bad though, namely its own _mstressN_
benchmark. There the RSS reaches 1 GiB and is twice as high as _tcmalloc_ and _jemalloc_.
After analyzing, we found that this was partly caused by the misconfiguration of the large object
pages in mimalloc and after adjusting it RSS dropped by 25% bringing it closer to the other allocators.
We hope to improve upon this in future work.


## Apple M5 Max

The following figures show the relative run times and the relative RSS
for the benchmark suite running on an Apple M5 Max with 32 GiB of memory (460 GiB/s) and 18 cores (6 S-cores and 12 P-cores).

<img width="90%" src="doc/bench-2026/bench-m5-time.svg"/>

_Relative run time against mimalloc (red bar) on a 32 GiB (460 GiB/s), 18-core Apple M5 Max with macOS 26.6.2.
Tested on 2026-09-23 with 3350 total runs over 28 benchmarks and 12 allocators (1 failing run)._

<img width="90%" src="doc/bench-2026/bench-m5-rss.svg"/>

_Relative RSS against mimalloc (red bar) on a 32 GiB 18-core Apple M5 Max._


## The mold Linker

Ueyama \[[20](#ref-20)] reports on the use of mimalloc in the context of [mold](https://github.com/rui314/mold), a highly scalable parallel linker.
Such application stresses the memory allocator, as dozens of threads allocate and free small objects
concurrently. They report that
"_linked against the glibc malloc instead, mold takes 1.15s rather than 0.89s [with mimalloc] on the Firefox debug build. Other scalable allocators land in between: jemalloc at 1.03s, tcmalloc at 1.09s, and tbbmalloc at 1.12s._"
They also experimented with a bump-pointer allocator that never frees objects, but this turned out to be ~10% slower,
perhaps confirming the advantage of cache local allocation through free list sharding \[[1](#ref-1)]. They conclude from this
result that "_replacing mimalloc with another general-purpose allocator is unlikely to yield a substantial further speedup._"




# References

- <a id="ref-1" name="ref-1"></a>\[1] Daan Leijen, Benjamin Zorn, and Leonardo de Moura.
  _Mimalloc: Free List Sharding in Action_.
  In Programming Languages and Systems (APLAS'19), LNCS 11893, Springer, 2019.
  [doi](https://doi.org/10.1007/978-3-030-34175-6_13),
  [technical report](https://www.microsoft.com/en-us/research/publication/mimalloc-free-list-sharding-in-action)

- <a id="ref-2" name="ref-2"></a>\[2] Daan Leijen. _mimalloc: A New, High-Performance, Scalable Memory Allocator for the Modern Era_.
  Microsoft Research blog, May 2026.
  [link](https://www.microsoft.com/en-us/research/blog/mimalloc-a-high-performance-scalable-memory-allocator-for-the-modern-era/)

- <a id="ref-3" name="ref-3"></a>\[3] Sanjay Ghemawat and Paul Menage. _TCMalloc: Thread-Caching Malloc_. 2007.
  [link](https://github.com/gperftools/gperftools/blob/gperftools-2.7/docs/tcmalloc.html)

- <a id="ref-4" name="ref-4"></a>\[4] A. H. Hunter, Chris Kennelly, Paul Turner, Darryl Gove, Tipp Moseley, and Parthasarathy Ranganathan.
  _Beyond Malloc Efficiency to Fleet Efficiency: A Hugepage-Aware Memory Allocator_.
  In 15th USENIX Symposium on Operating Systems Design and Implementation (OSDI'21), pages 257–273, 2021.
  [link](https://www.usenix.org/conference/osdi21/presentation/hunter)

- <a id="ref-5" name="ref-5"></a>\[5] Google. _TCMalloc: Thread-Caching Malloc -- Design Documentation_. 2021.
  [link](https://google.github.io/tcmalloc/design.html)

- <a id="ref-6" name="ref-6"></a>\[6] Jason Evans. _A Scalable Concurrent malloc(3) Implementation for FreeBSD_.
  In Proceedings of BSDCan 2006, Ottawa, Canada, May 2006.
  [pdf](https://people.freebsd.org/~jasone/jemalloc/bsdcan2006/jemalloc.pdf)

- <a id="ref-7" name="ref-7"></a>\[7] Jason Evans. _Scalable Memory Allocation Using jemalloc_. Facebook Engineering blog, January 2011.
  [link](https://engineering.fb.com/2011/01/03/core-infra/scalable-memory-allocation-using-jemalloc/)

- <a id="ref-8" name="ref-8"></a>\[8] Jason Evans. _jemalloc Postmortem_. June 2025.
  [link](https://jasone.github.io/2025/06/12/jemalloc-postmortem/)

- <a id="ref-9" name="ref-9"></a>\[9] Alexey Kukanov, and Michael J Voss.
   _The Foundations for Scalable Multi-Core Software in Intel Threading Building Blocks._
   Intel Technology Journal 11 (4). 2007

- <a id="ref-10" name="ref-10"></a>\[10] Richard L. Hudson, Bratin Saha, Ali-Reza Adl-Tabatabai, and Benjamin C. Hertzberg.
  _McRT-Malloc: A Scalable Transactional Memory Allocator_.
  In Proceedings of the 5th International Symposium on Memory Management (ISMM'06), pages 74–83, 2006.
  [doi](https://doi.org/10.1145/1133956.1133967)

- <a id="ref-11" name="ref-11"></a>\[11] Emery D. Berger, Kathryn S. McKinley, Robert D. Blumofe, and Paul R. Wilson.
   _Hoard: A Scalable Memory Allocator for Multithreaded Applications_
   the Ninth International Conference on Architectural Support for Programming Languages and Operating Systems (ASPLOS-IX). Cambridge, MA, November 2000.
   [pdf](http://www.cs.utexas.edu/users/mckinley/papers/asplos-2000.pdf)

- <a id="ref-12" name="ref-12"></a>\[12] Doug Lea. _A Memory Allocator_. 1996.
  [link](https://gee.cs.oswego.edu/dl/html/malloc.html)

- <a id="ref-13" name="ref-13"></a>\[13] Leonardo de Moura and Sebastian Ullrich. _The Lean 4 Theorem Prover and Programming Language_.
  In Automated Deduction -- CADE 28, pages 625–635, 2021.
  [doi](https://doi.org/10.1007/978-3-030-79876-5_37)

- <a id="ref-14" name="ref-14"></a>\[14] D. Grunwald, B. Zorn, and R. Henderson.
  _Improving the cache locality of memory allocation_. In R. Cartwright, editor,
  Proceedings of the Conference on Programming Language Design and Implementation, pages 177–186, New York, NY, USA, June 1993. [pdf](http://citeseer.ist.psu.edu/viewdoc/download?doi=10.1.1.43.6621&rep=rep1&type=pdf)

- <a id="ref-15" name="ref-15"></a>\[15] J. Barnes and P. Hut. _A hierarchical O(n*log(n)) force-calculation algorithm_. Nature, 324:446-449, 1986.

- <a id="ref-16" name="ref-16"></a>\[16] C. Lever, and D. Boreham. _Malloc() Performance in a Multithreaded Linux Environment._
  In USENIX Annual Technical Conference, Freenix Session. San Diego, CA. Jun. 2000.
  Available at <https://github.com/kuszmaul/SuperMalloc/tree/master/tests>

- <a id="ref-17" name="ref-17"></a>\[17] Bradley C. Kuszmaul. _SuperMalloc: A Super Fast Multithreaded Malloc for 64-Bit Machines_.
  In Proceedings of the 2015 International Symposium on Memory Management (ISMM'15), pages 41–55, 2015.
  [doi](https://doi.org/10.1145/2754169.2754178)

- <a id="ref-18" name="ref-18"></a>\[18] P. Larson and M. Krishnan. _Memory allocation for long-running server applications_.
  In ISMM, Vancouver, B.C., Canada, 1998. [pdf](http://citeseer.ist.psu.edu/viewdoc/download?doi=10.1.1.45.1947&rep=rep1&type=pdf)

- <a id="ref-19" name="ref-19"></a>\[19] Timothy Crundal. _Reducing Active-False Sharing in TCMalloc_. 2016. CS16S1 project at the Australian National University. [pdf](http://courses.cecs.anu.edu.au/courses/CSPROJECTS/16S1/Reports/Timothy_Crundal_Report.pdf)

- <a id="ref-20" name="ref-20"></a>\[20] Rui Ueyama. _mold: A Massively Parallel Linker_. arXiv:2608.23228, 2026.
  [link](https://arxiv.org/abs/2608.23228)

- <a id="ref-21" name="ref-21"></a>\[21] Bobby Powers, David Tench, Emery D. Berger, and Andrew McGregor.
 _Mesh: Compacting Memory Management for C/C++_
 In Proceedings of the 40th ACM SIGPLAN Conference on Programming Language Design and Implementation (PLDI'19), June 2019, pages 333-–346.


# Previous Performance Results (2021)

Last update: 2021-01-30.\
(Note 2026-09-01: this is a while ago now, many of these allocators have improved over time as well. YMMV.)

We tested _mimalloc_ against many other top allocators over a wide
range of benchmarks, ranging from various real world programs to
synthetic benchmarks that see how the allocator behaves under more
extreme circumstances. In our benchmark suite, _mimalloc_ outperforms other leading
allocators (_jemalloc_, _tcmalloc_, _Hoard_, etc), and has a similar memory footprint. A nice property is that it
does consistently well over the wide range of benchmarks.

General memory allocators are interesting as there exists no algorithm that is
optimal -- for a given allocator one can usually construct a workload
where it does not do so well. The goal is thus to find an allocation
strategy that performs well over a wide range of benchmarks without
suffering from (too much) underperformance in less common situations.

As always, interpret these results with care since some benchmarks test synthetic
or uncommon situations that may never apply to your workloads. For example, most
allocators do not do well on `xmalloc-testN` but that includes even the best
industrial allocators like _jemalloc_ and _tcmalloc_ that are used in some of
the world's largest systems (like Chrome or FreeBSD).

Also, the benchmarks here do not measure the behaviour on very large and long-running server workloads,
or worst-case latencies of allocation. Much work has gone into `mimalloc` to work well on such
workloads (for example, to reduce virtual memory fragmentation on long-running services)
but such optimizations are not always reflected in the current benchmark suite.

We show here only an overview -- for
more specific details and further benchmarks we refer to the
[technical report](https://www.microsoft.com/en-us/research/publication/mimalloc-free-list-sharding-in-action).
The benchmark suite is automated and available separately
as [mimalloc-bench](https://github.com/daanx/mimalloc-bench).


## Benchmark Results on a 16-core AMD 5950x (Zen3)

Testing on the 16-core AMD 5950x processor at 3.4Ghz (4.9Ghz boost), with
32GiB memory at 3600Mhz, running	Ubuntu 20.04 with glibc 2.31 and GCC 9.3.0.

We measure three versions of _mimalloc_: the main version `mi` (tag:v1.7.0),
the new v2.0 beta version as `xmi` (tag:v2.0.0), and the main version in secure mode as `smi` (tag:v1.7.0).

The other allocators are
Google's [_tcmalloc_](https://github.com/gperftools/gperftools) (`tc`, tag:gperftools-2.8.1) used in Chrome,
Facebook's [_jemalloc_](https://github.com/jemalloc/jemalloc) (`je`, tag:5.2.1) by Jason Evans used in Firefox and FreeBSD,
the Intel thread building blocks [allocator](https://github.com/intel/tbb) (`tbb`, tag:v2020.3),
[rpmalloc](https://github.com/mjansson/rpmalloc) (`rp`,tag:1.4.1) by Mattias Jansson,
the original scalable [_Hoard_](https://github.com/emeryberger/Hoard) (git:d880f72) allocator by Emery Berger \[[11](#ref-11)],
the memory compacting [_Mesh_](https://github.com/plasma-umass/Mesh) (git:67ff31a) allocator by
Bobby Powers _et al_ \[[21](#ref-21)],
and finally the default system allocator (`glibc`, 2.31) (based on _PtMalloc2_).

<img width="90%" src="doc/bench-2021/bench-amd5950x-2021-01-30-a.svg"/>
<img width="90%" src="doc/bench-2021/bench-amd5950x-2021-01-30-b.svg"/>

Any benchmarks ending in `N` run on all 32 logical cores in parallel.
Results are averaged over 10 runs and reported relative
to mimalloc (where 1.2 means it took 1.2&times; longer to run).
The legend also contains the _overall relative score_ between the
allocators where 100 points is the maximum if an allocator is fastest on
all benchmarks.

The single threaded _cfrac_ benchmark by Dave Barrett is an implementation of
continued fraction factorization which uses many small short-lived allocations.
All allocators do well on such common usage, where _mimalloc_ is just a tad
faster than _tcmalloc_ and
_jemalloc_.

The _leanN_ program is interesting as a large realistic and
concurrent workload of the [Lean](https://github.com/leanprover/lean)
theorem prover compiling its own standard library, and there is a 13%
speedup over _tcmalloc_. This is
quite significant: if Lean spends 20% of its time in the
allocator that means that _mimalloc_ is 1.6&times; faster than _tcmalloc_
here. (This is surprising as that is not measured in a pure
allocation benchmark like _alloc-test_. We conjecture that we see this
outsized improvement here because _mimalloc_ has better locality in
the allocation which improves performance for the *other* computations
in a program as well).

The single threaded _redis_ benchmark again show that most allocators do well on such workloads.

The _larsonN_ server benchmark by Larson and Krishnan \[[18](#ref-18)] allocates and frees between threads. They observed this
behavior (which they call _bleeding_) in actual server applications, and the benchmark simulates this.
Here, _mimalloc_ is quite a bit faster than _tcmalloc_ and _jemalloc_ probably due to the object migration between different threads.

The _mstressN_ workload performs many allocations and re-allocations,
and migrates objects between threads (as in _larsonN_). However, it also
creates  and destroys the _N_ worker threads a few times keeping some objects
alive beyond the life time of the allocating thread. We observed this
behavior in many larger server applications.

The [_rptestN_](https://github.com/mjansson/rpmalloc-benchmark) benchmark
by Mattias Jansson is a allocator test originally designed
for _rpmalloc_, and tries to simulate realistic allocation patterns over
multiple threads. Here the differences between allocators become more apparent.

The second benchmark set tests specific aspects of the allocators and
shows even more extreme differences between them.

The _alloc-test_, by
[OLogN Technologies AG](http://ithare.com/testing-memory-allocators-ptmalloc2-tcmalloc-hoard-jemalloc-while-trying-to-simulate-real-world-loads/), is a very allocation intensive benchmark doing millions of
allocations in various size classes. The test is scaled such that when an
allocator performs almost identically on _alloc-test1_ as _alloc-testN_ it
means that it scales linearly.

The _sh6bench_ and _sh8bench_ benchmarks are
developed by [MicroQuill](http://www.microquill.com/) as part of SmartHeap.
In _sh6bench_ _mimalloc_ does much
better than the others (more than 2.5&times; faster than _jemalloc_).
We cannot explain this well but believe it is
caused in part by the "reverse" free-ing pattern in _sh6bench_.
The _sh8bench_ is a variation with object migration
between threads; whereas _tcmalloc_ did well on _sh6bench_, the addition of object migration causes it to be 10&times; slower than before.

The _xmalloc-testN_ benchmark by Lever and Boreham \[[16](#ref-16)] and Christian Eder, simulates an asymmetric workload where
some threads only allocate, and others only free -- they observed this pattern in
larger server applications. Here we see that
the _mimalloc_ technique of having non-contended sharded thread free
lists pays off as it outperforms others by a very large margin. Only _rpmalloc_, _tbb_, and _glibc_ also scale well on this benchmark.

The _cache-scratch_ benchmark by Emery Berger \[[11](#ref-11)], and introduced with
the Hoard allocator to test for _passive-false_ sharing of cache lines.
With a single thread they all
perform the same, but when running with multiple threads the potential allocator
induced false sharing of the cache lines can cause large run-time differences.
Crundal \[[19](#ref-19)] describes in detail why the false cache line sharing occurs in the _tcmalloc_ design, and also discusses how this
can be avoided with some small implementation changes.
Only the _tbb_, _rpmalloc_ and _mesh_ allocators also avoid the
cache line sharing completely, while _Hoard_ and _glibc_ seem to mitigate
the effects. Kukanov and Voss \[[9](#ref-9)] describe in detail
how the design of _tbb_ avoids the false cache line sharing.


## On a 36-core Intel Xeon

For completeness, here are the results on a big Amazon
[c5.18xlarge](https://aws.amazon.com/ec2/instance-types/#Compute_Optimized) instance
consisting of a 2&times;18-core Intel Xeon (Cascade Lake) at 3.4GHz (boost 3.5GHz)
with 144GiB ECC memory, running	Ubuntu 20.04 with glibc 2.31, GCC 9.3.0, and
Clang 10.0.0. This time, the mimalloc allocators (mi, xmi, and smi) were
compiled with the Clang compiler instead of GCC.
The results are similar to the AMD results but it is interesting to
see the differences in the _larsonN_, _mstressN_, and _xmalloc-testN_ benchmarks.

<img width="90%" src="doc/bench-2021/bench-c5-18xlarge-2021-01-30-a.svg"/>
<img width="90%" src="doc/bench-2021/bench-c5-18xlarge-2021-01-30-b.svg"/>


## Peak Working Set

The following figure shows the peak working set (rss) of the allocators
on the benchmarks (on the c5.18xlarge instance).

<img width="90%" src="doc/bench-2021/bench-c5-18xlarge-2021-01-30-rss-a.svg"/>
<img width="90%" src="doc/bench-2021/bench-c5-18xlarge-2021-01-30-rss-b.svg"/>

Note that the _xmalloc-testN_ memory usage should be disregarded as it
allocates more the faster the program runs. Similarly, memory usage of
_larsonN_, _mstressN_, _rptestN_ and _sh8bench_ can vary depending on scheduling and
speed. Nevertheless, we hope to improve the memory usage on _mstressN_
and _rptestN_ (just as _cfrac_, _larsonN_ and _sh8bench_ have a small working set which skews the results).
