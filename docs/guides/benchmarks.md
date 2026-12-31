# Benchmarks vs SBCL 2.7.0

Times are the median of three runs on x86-64 Linux, comparing Arterial against [SBCL 2.7.0](https://sourceforge.net/projects/sbcl/files/sbcl/2.7.0/) ([sbcl.org](https://www.sbcl.org/)). Lower is better for elapsed time and pause latency. Higher is better for requests per second.

## HTTP request throughput by implementation

Comparison of six tested HTTP/1.1 keep-alive servers running on the same x86-64 Linux development machine (higher is better, requests per second). Pipeline depth is the number of HTTP requests a client sends back-to-back on one connection before waiting for responses.

| Workload | SBCL 2.7 | Arterial | C | Rust | Go | Blood |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 8 workers, 1 request at a time | 607,406 | **626,668** | 593,435 | 622,928 | 473,583 | 614,457 |
| 4 workers, up to 16 pipelined requests per connection | 6,004,806 | 5,947,435 | **6,128,611** | 5,977,183 | 3,291,660 | 5,799,115 |
| 8 workers, up to 16 pipelined requests per connection | 9,756,882 | 9,647,250 | 8,914,832 | **9,791,358** | 6,432,787 | 9,521,811 |
| 12 workers, up to 16 pipelined requests per connection | 8,137,778 | 8,589,988 | 8,735,267 | 8,767,747 | **9,364,739** | 8,798,782 |

Resident memory (RSS) at 8 workers, up to 16 pipelined requests per connection: SBCL 2.7 98.9 MB, Arterial 38.9 MB, C 20.0 MB, Rust 18.6 MB, Go 12.2 MB, Blood 9.3 MB.

## Arterial vs. SBCL 2.7 on Common Lisp workloads

Six representative workloads using portable, default-safety Common Lisp (lower is better). Ratio is `Arterial / SBCL 2.7`; values below `1.00x` mean Arterial is faster.

| Workload | Arterial (ms) | SBCL 2.7 (ms) | Ratio |
| --- | ---: | ---: | ---: |
| Cold-load and run CL-PPCRE | 167.8 | 1,913.5 | 0.09x |
| Octet-vector loop | 2.4 | 58.6 | 0.04x |
| Fixnum loop | 141.5 | 282.0 | 0.50x |
| Double-float loop | 84.6 | 162.0 | 0.52x |
| `FORMAT` | 35.1 | 63.9 | 0.55x |
| Eight-thread stop-the-world garbage-collection pause | 0.87 | 8.79 | 0.10x |

> [!NOTE] On **Cold-load and run CL-PPCRE**, Arterial compiles `.lisp` files in memory while SBCL writes `.fasl` files to disk. Both runs execute `ALL-MATCHES` and check the output.

## Full Common Lisp suites

### Garbage collection and heap management

Arterial combines a copying collector with a nonmoving, mark-swept large-object space (LOS) for pointer-free `KIND_RAW`, `KIND_STRING`, and large `KIND_VECTOR` payloads of 64 KiB or more. A 4 KiB card-mark write barrier tracks references from LOS vectors back into the semispace. Weak pointers, weak hash tables, and finalizers track LOS objects.

Stop-the-world garbage collection pauses all mutator threads at a safepoint before collecting.

<!-- CHART:gc_pauses -->

| Workload | Arterial (ms) | SBCL 2.7 (ms) | Ratio |
| --- | ---: | ---: | ---: |
| `gc-live-symbols-1k` | 0.10 | 4.92 | 0.02x |
| `gc-mt-stw-pauses-4t` (4-thread pause) | 0.71 | 9.17 | 0.08x |
| `gc-mt-stw-pauses-8t` (8-thread pause) | 0.87 | 8.79 | 0.10x |
| `gc-live-symbols-100k` | 2.30 | 13.67 | 0.17x |
| `gc-live-strings-150mb` | 6.49 | 15.91 | 0.41x |
| `gc-live-raw-octets-150mb` | 6.50 | 15.89 | 0.41x |
| `gc-young-churn` | 38.85 | 84.49 | 0.46x |
| `gc-live-arrays-150mb` | 8.87 | 15.77 | 0.56x |
| `gc-mt-churn-warm-4t` | 43.63 | 70.07 | 0.62x |
| `gc-mt-churn-warm-1t` | 42.86 | 65.37 | 0.66x |
| `gc-mt-churn-warm-8t` | 64.27 | 87.32 | 0.74x |
| `gc-rest-and-closure` | 73.61 | 92.46 | 0.80x |
| `gc-mutation-heavy` | 106.03 | 97.01 | 1.09x |
| `gc-live-lists-50mb` | 17.78 | 15.48 | 1.15x |
| `gc-live-lists-150mb` | 16.58 | 13.29 | 1.25x |
| `gc-mt-churn-cold-8t` | 167.04 | 90.03 | 1.86x |
| `gc-mt-churn-cold-1t` | 141.73 | 66.93 | 2.12x |
| `gc-mt-churn-cold-4t` | 143.93 | 66.35 | 2.17x |

### Core compute suite

<!-- CHART:core_compute -->

| Workload | Arterial (ms) | SBCL 2.7 (ms) | Ratio |
| --- | ---: | ---: | ---: |
| `fib30` (`(fib 33)`) | 76.51 | 103.20 | 0.74x |
| `tak` (100x `(tak 18 12 6)`) | 51.48 | 58.63 | 0.88x |
| `cons200k` (10x 200k cons cells) | 47.16 | 53.31 | 0.88x |
| `clos-dispatch` (500k calls) | 20.93 | 22.83 | 0.92x |
| `amop-slot-read` (200k SVUC reads) | 4.30 | 4.61 | 0.93x |
| `hash50k` (10x 50k `eql` get/set) | 42.79 | 31.82 | 1.34x |

### Scalar, runtime, and CLOS/AMOP suite

<!-- CHART:scalar_runtime -->

| Workload | Arterial (ms) | SBCL 2.7 (ms) | Ratio | Implementation |
| --- | ---: | ---: | ---: | --- |
| `scalar-octet-vec` | 2.44 | 58.57 | 0.04x | Hoisted `RAW_OCTETS` guard and SSE2 loop |
| `cold-load-cl-ppcre` | 167.79 | 1,913.48 | 0.09x | In-memory compile vs SBCL `.fasl` |
| `runtime-handler-case-ok` | 6.74 | 30.00 | 0.23x | Stack-allocated handler frames |
| `runtime-member-10` | 5.91 | 16.51 | 0.36x | Fused native `MemberEq` walk |
| `scalar-fixnum-loop` | 141.54 | 282.02 | 0.50x | Bounded tagless fixnum loop with register pinning |
| `scalar-double-float` | 84.61 | 161.96 | 0.52x | Guarded unboxed SSE2 with MXCSR replay |
| `runtime-format` | 35.05 | 63.94 | 0.55x | Single-buffer path and 2-digit table |
| `runtime-handler-case-err` | 9.35 | 15.08 | 0.62x | Inlined simple condition constructors |
| `runtime-string-downcase` | 33.81 | 49.25 | 0.69x | Branchless SWAR ASCII loop |
| `runtime-hash-grow` | 22.04 | 31.62 | 0.70x | 32-bit hash slots and linear rehash |
| `scalar-bignum-add-mul` | 126.86 | 178.85 | 0.71x | Stack fast paths and leaf arithmetic stubs |
| `amop-cust-svuc` | 18.26 | 23.67 | 0.77x | Cached custom SVUC effective method |
| `clos-cnm` | 21.38 | 21.48 | 1.00x | Pure `call-next-method` forwarding |
| `clos-poly8-200k` | 8.29 | 7.76 | 1.07x | Hash-PIC stub |
| `clos-make-instance` | 23.18 | 21.24 | 1.09x | Descriptor fast path and `%make-instance-3` |
| `clos-mono-200k` | 5.87 | 4.25 | 1.38x | Dedicated `gf_mono_stub` |
| `amop-def-svuc` | 17.02 | 12.24 | 1.39x | Default `slot-value-using-class` |
| `clos-poly4-200k` | 8.32 | 4.69 | 1.77x | Hash-PIC stub |

### Where SBCL 2.7 leads

SBCL 2.7 is faster on `clos-poly4-200k` (1.77x), `amop-def-svuc` (1.39x), `clos-mono-200k` (1.38x), `hash50k` (1.34x), `gc-live-lists-50mb` (1.15x), `gc-live-lists-150mb` (1.25x), and un-precompiled cold multi-threaded churn (`1.86x`–`2.17x`). Precompiled warm multi-threaded churn is faster on Arterial (`0.62x`–`0.74x`).

## Threads and loopback networking

In a separate microbenchmark run (30 explicit stop-the-world collections under four allocating workers):

- **Thread spawn and join:** p50 0.032 ms, p95 0.057 ms (78.95 ms total with the 16-worker idle thread pool).
- **Live memory per idle thread:** 96.0 KB (16 live threads: 17,052 KB vs 15,516 KB before spawning).
- **30-collection stop-the-world GC pause:** p50 0.980 ms, p95 1.101 ms, max 1.102 ms.
- **TCP loopback echo:** 64 B p50 77.0 us, p95 109.0 us, p99 683.0 us; 2 MiB 43.3 ms (46.2 MiB/s).
- **TLS 1.3 loopback echo:** 64 B p50 129.0 us, p95 173.0 us, p99 889.0 us; 2 MiB 69.8 ms (28.7 MiB/s).

## Methodology

- **Hardware and OS:** x86-64 Linux host with 50 logical cores.
- **Arterial version and build flags:** Release `0.0.1` built with Blood 0.0.24 and `--lto full`. Default heap: 1 GiB semispace (2 GiB reserved).
  - Common Lisp suites, GC/heap suite, threads, loopback TCP/TLS, and HTTP/1.1 keep-alive table: measured 2026-12-30 on the `0.0.1` release tree.
  - Full ANSI (21,953 tests) and 50-library corpus load test: measured 2026-12-30 before the final `io_uring` networking additions.
- **Baseline compiler:** [SBCL 2.7.0](https://sourceforge.net/projects/sbcl/files/sbcl/2.7.0/) ([sbcl.org](https://www.sbcl.org/)) built from the official tarball with `--fancy --without-sb-core-compression`, default runtime settings.
- **Timers:** `get-internal-real-time` on Arterial and `sb-ext:get-time-of-day` on SBCL (both 1 us resolution), median of 3 runs. Short workloads (under 20 ms) show run-to-run variance.
- **HTTP server benchmark setup:** `loadgen_mt` with 256 concurrent connections for 2 seconds, 0 errors. All `io_uring` servers use sparse fixed files (`ulimit -n >= 4096`), `SO_REUSEPORT`, and batch up to 32 responses per `SEND` SQE with a 2,560-byte buffer. Go uses `wbuf=4096`.
- **Kernel profiling (`bpftrace`):** Replacing the global `io_uring` mutex with cache-line-aligned lock-free slots eliminated `futex` syscalls (`6,235,244 -> 0`) and cut total syscalls by 90.6% (`6,624,063 -> 623,009`, all `io_uring_enter`). Adding lock-free safepoint parking and a 16-worker idle thread pool cut 8-thread churn syscalls by 52.9% (`97,512 -> 45,906`).
- **Historical comparison note:** Earlier pre-release runs compared against SBCL 2.2.9.debian. Upgrading the baseline to SBCL 2.7.0 improved SBCL's `scalar-double-float` time from 1,590 ms to 162 ms; adding guarded unboxed SSE2 loops in Arterial brought Arterial to 84.61 ms.
- **Known issue:** See [Compatibility & limits](../reference/compatibility.md#known-issues) for the deep `let*`/`flet`/`tagbody` unhandled-error crash in `0.0.1`.
