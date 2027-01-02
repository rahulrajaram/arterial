# Changelog

Notable milestones for Arterial Common Lisp on Linux x86-64.

## 0.0.4 (2027-01-02) — Live ST/MT code GC, unforgeable handles, and concurrency fixes

### Added
- **Live code and constant reclamation (ST and MT):** Extended garbage collection to reclaim unreferenced compiled code units and exclusive constant slots automatically during running loops, both single-threaded (on explicit `arterial:gc` and automatic `make_room`) and multi-threaded (main-coordinated STW GC tracing all active thread resume PCs, parked/nested stacks, retained reapable entries, finalizers, and FFI callbacks). Continuous metaprogramming benchmarks with bounded live sets now flatline at 0 bytes/iter leaked in both ST and MT modes (778–817 units / 112–118 KiB reclaimed per 400 iterations).
- **Runtime introspection (`arterial:runtime-stats`):** Added 22-entry plist reporting collections, heap/LOS/code/constant/symbol usage, reclaimed units/bytes, code epoch, PIC installs/bails, `enter_by` count, and MT state.
- **Authoritative function-header checks:** Centralized `GENERIC`/`FUNCALLABLE`/`SVUC_MAKER` layouts in `src/object.blood` with stricter parity and bounds checks in `src/verify.blood`.

### Security
- **Unforgeable opaque handles:** Replaced forgeable simple-vector representations for threads, locks, recursive locks, condition variables, and foreign pointers with two `KIND_BOX` subkinds (`OPAQUE_PTR` storing raw 64-bit addresses without bignum allocation, and `OPAQUE_NAMED` storing a traced name slot plus raw tag/ID). Removed raw negative-fixnum CV broadcasts from `%cv-notify` and added host-verified `HandleInfo` checks.

### Fixed
- **MT torn-publication race in `enter_pic` / `enter_by`:** Serialized generic-function inline-cache updates with a non-GC stop-the-world pause (`arterial_stw_enter`/`arterial_stw_leave`).
- **Thread-creation handle publication race (latent since v0.0.1):** Passed the pre-allocated `OPAQUE_NAMED` handle into `arterial_thread_spawn` so `t->thread_obj` and the raw thread ID are published before linking or waking the worker.
- **Non-atomic FFI `errno` capture (latent since v0.0.1):** Captured `errno` into thread-local `g_last_ffi_errno` immediately after `ffi_call` so intervening mutex/runtime calls in `ffi_leave_blocked` cannot clobber `arterial:foreign-errno`.
- **3 MiB TLAB/LOS reservation flake (latent since v0.0.1):** Replaced the single-shot collection flag in `has_room_for_los_bytes` with a bounded 3-GC retry when concurrent TLAB churn consumes headroom between `stw_collect` and `meta_lock`.
- **STW GC pause overhead from MT code GC:** Replaced the second full-heap pass (`mark_functions_in`) with entry-PC recording inside the existing Cheney scan (`Copier.fn_pcs`), added `[recl_lo, recl_hi)` bounds gating, and added an `any_dead` pre-check before copying `rt.units`. Across 7 interleaved rounds vs M0 baseline, this cut 81% of the regression (p50 `1.337 -> 1.020 ms` vs M0 `0.945 ms`; p95 `1.498 -> 1.131 ms` vs M0 `1.078 ms`; max `1.539 -> 1.169 ms` vs M0 `1.146 ms`).
- **Slow stress-test timeouts:** Added per-shard `--timeout=...=120` overrides in `tests/quick.sh` for the 4 known non-`@tag("full")` >30s stress tests instead of skipping them.

## 0.0.3 (2027-01-01) — Blood 0.0.30 toolchain upgrade and GENERIC closure GC fix

### Fixes
- **GENERIC closure header-size mismatch (heap corruption):** Commit `a30872ec` bumped `GENERIC_CAPTURES` from 5 to 6, making ordinary generic closures 7 value words (64 bytes, no padding word), while `make_generic` still stamped `header(KIND_FUNCTION, 7, 8)` (80 bytes). Every generic function therefore overlapped the next 16 bytes in the heap, causing GC scanning and verification failures (`check_words` at `src/verify.blood:412`/`466`) once inline 6-argument vector allocation (`97ef6e8e`) shifted heap layout.
  - Bumped `GENERIC_CAPTURES` to 7 (8 value words -> 80 bytes with a zero padding word that safely becomes the 8 raw bytes of `GENERIC`, preserving `object_size` across `make_generic`).
  - Added explicit `object_size` parity assertions in both `make_generic` and `make_funcallable`.
  - Kept `maybe_wrap_slot_value` at 7 values (64 bytes) to match its `has_room(64)` reservation.
  - Added the unused `pad` capture in `%wrap-discriminating-fn` and `%entry-*` closures in `src/prelude.blood`, and cleared capture 6 to `NIL` in `enter_pic`.
  - Note: published pre-release `v0.0.2` (`b8cda04d`) predates this fix.

### Toolchain & Performance (Blood 0.0.22 vs 0.0.30, commit `eb604aaf`, `--lto full`)
- **Upgraded pinned compiler to Blood 0.0.30** (after validating 0.0.29; Blood 0.0.29 and 0.0.30 produce bit-for-bit identical full-LTO binaries, sha256 `73473be5e7060b300c08898868a3fdc8b53bfe6af6cd6eab0c923b3fc28f2393`). Updated CI, `README.md`, `LIMITS.md`, and docs.
- **Binary size:** 4.2 MB (0.0.22) -> 4.0 MB (0.0.30), ~5% smaller.
- **Microbenchmarks & startup (median of 5 interleaved rounds):** all ratios within `0.98x`–`1.04x` (noise level):
  - `startup_eval`: 11.09 -> 11.31 ms (+2.0%, 1.02x)
  - `ash_pos_200k`: 5.574 -> 5.447 ms (-2.3%, 0.98x)
  - `mul_pos_200k`: 3.620 -> 3.551 ms (-1.9%, 0.98x)
  - `ldb_200k`: 2.132 -> 2.141 ms (+0.4%, 1.00x)
  - `ldb_manual_200k`: 2.105 -> 2.183 ms (+3.7%, 1.04x)
  - `mask64_200k`: 2.375 -> 2.334 ms (-1.7%, 0.98x)
  - `mask32_200k`: 2.181 -> 2.152 ms (-1.3%, 0.99x)
  - `vector4_100k`: 3.057 -> 3.079 ms (+0.7%, 1.01x)
  - `make_array4_100k`: 17.614 -> 17.535 ms (-0.4%, 1.00x)
  - `pos_builtin_100k`: 21.914 -> 21.910 ms (0.0%, 1.00x)
  - `pos_manual_100k`: 12.744 -> 13.079 ms (+2.6%, 1.03x)
- **Full suite (`run_benchmarks.py`, median of 3 runs):** no broad regression (`fib30` 78.64 -> 78.94 ms, `cons200k` 52.98 -> 51.98 ms, `hash50k` 39.99 -> 40.18 ms, `clos-dispatch` 19.75 -> 19.97 ms, `amop-slot-read` 4.15 -> 4.25 ms, thread spawn p50 0.037 -> 0.041 ms, TCP 2 MiB echo 47.1 -> 47.5 MiB/s, TLS 2 MiB echo 27.3 -> 26.4 MiB/s).
  - `tak` jittered across runs: initial 42.31 vs 51.47 ms, 5 interleaved rounds median 44.52 (37.19–46.32) vs 47.14 (30.42–51.72) ms, 3 extra paired runs had 0.0.30 faster 2/3 (41.05 vs 46.59, 51.03 vs 54.48, 52.13 vs 51.83 ms).
  - **STW GC pause note:** across 3 paired runs (`count=30`, 4 allocating threads), 0.0.30 showed slightly higher pause times (p50 `0.658 / 0.871 / 0.923 ms` vs `0.450 / 0.859 / 0.888 ms`; max `1.028 / 1.258 / 1.132 ms` vs `0.595 / 1.023 / 0.992 ms`). Because the harness times explicit collections end-to-end, that measurement blends safepoint wait/OS scheduling, collector tracing/copying, and thread resumption; follow-up is to split safepoint wait from collector body time if investigating further.
- **Verification on Blood 0.0.30:** `blood check` ok; `prelude_parens.py` (1431/0), `numbers.py` (377/0), `stores.py` (607/0); 888/888 unit tests accounted for (`mop_tests.blood` 16/16, `defclass`/`collector`/`read_structure`/`types` all pass with 120s timeout for 3 slow stress tests, thread TLAB/LOS test pass); ANSI Common Lisp suite `21943 pass, 10 known fail, 0 refused, 0 crashed, 0 unrunnable` of `21953`.
- **Independent review:** `gpt-6.3-astra` confirmed no broad regression, agreed the `eb604aaf` header-size fix is sound, and found no other size-changing live-object header overwrites in `src/`.

## 0.0.2 (2026-12-31) — Tagbody pinning fix, bitwise/vector fast paths, and io_uring pending resync

### Fixes
- **Tagbody variable-pinning miscompile:** Fixed `gen_tagbody` failing to save/restore `f.variables` across the fast/slow loop split, which could cause nested tagbodies in the slow path to load `rbx` from uninitialized inner `let` slots before the `let` executed. Non-parameter variable slots are now reset to `0` on scope exit in `gen_let`, `gen_labels`, `gen_bind_values`, `gen_checked`, and `gen_handler_case_stack`.
- **`io_uring` pending-count resync:** Resync `u->pending` from `sq_tail - sq_head` after the `art_uring_exec_batch` enter loop so `ETIME`, `EINTR`, and `EAGAIN` cannot drift the pending count.

### Performance
- **Inline constant positive `ash`:** Fast paths for shifts `0` and `1..62` with signed round-trip overflow checking (`21.4x` faster on `ash_pos_200k` microbenchmark vs c55).
- **Inline `ldb`:** Lower `(ldb (byte size pos) x)` with literal fixnum `size` and `pos` in `0..62` (when unshadowed and not `notinline`) directly to shift and mask (`38.8x` faster, parity with SBCL 2.7.0).
- **Inline 64-bit mask `logand`:** Fast path for `(logand non-neg-fixnum pos-bignum-const)` in both operand orders using `limb[0] << 1` (`15.2x` faster on `#xffffffffffffffff` mask).
- **Inline `vector`:** Direct bump allocation for `0..8` argument `(vector ...)` calls, skipping `&rest` consing and host calls (`6.2x` faster on `vector4_100k`).
- **Fast `POSITION`:** Direct loop fast path on vectors and strings when `:key`, `:test`, `:test-not`, and `:from-end` are `nil` (`3.2x` faster on `pos_builtin_100k`).

## 0.0.1 (2026-12-31) — Initial pre-alpha public release

### Compiler, runtime, and GC
- **Native x86-64 compiler:** Reader, macro expander, and direct x86-64 code emitter built in Blood 0.0.24 (`--lto full`), covering most of [ANSI Common Lisp](https://www.lispworks.com/documentation/HyperSpec/Front/index.htm), CLOS/AMOP, ASDF/UIOP, Gray streams, and CFFI.
- **Large-Object Space (LOS) and GC:** Copying collector with a nonmoving, mark-swept large-object space for `KIND_RAW`, `KIND_STRING`, and `KIND_VECTOR` payloads >= 64 KiB, card-mark write barriers, weak references/hash tables, and finalizers.
- **Scalar and runtime performance vs SBCL 2.7.0:** Guarded unboxed SSE2 double-float loops (`0.52x`), bounded fixnum loops (`0.50x`), specialized `RAW_OCTETS` loops (`0.04x`), leaf-helper native ABI, inline bump allocation, cached `FORMAT`, and 8-thread stop-the-world GC pauses at `0.87 ms` vs `8.79 ms`.
- **Concurrency and networking:** Shared-memory OS threads with lock-free safepoint parking, 16-worker idle thread pool, TCP/UDP, OpenSSL TLS 1.2–1.3, Linux `epoll`, and lock-free Linux `io_uring` reactor with sparse fixed files, multishot accept, `URING-BUF-GET`, `URING-RING-FD`, and timed `URING-EXEC-BATCH` (`626.7k req/s` unbatched, `9.65M req/s` at pipeline depth 16, `38.9 MB` RSS).
- **Conformance and ecosystem:** 995/1,012 standard symbol roles supported (16 partial, 1 refused), 21,943/21,953 ANSI CL tests passing (10 confirmed non-bugs, 0 refused/crashed), 50/50 corpus libraries loadable (34 unpatched, 16 with overlays), 12 upstream library test suites passing, and 898/898 release unit tests passing.
- **Static prelude safety:** `tests/prelude_parens.py` checks balanced syntax and single top-level forms across all embedded standard-library definitions in ~0.2 s.

### CLI, diagnostics, and release engineering
- **CLI and diagnostics:** Subcommands (`run`, `eval`, `check`, `explain`, `build`, `help`), `--max-calls`, `--diagnostics` JSONL output, `--diagnostics-restarts`, exit codes 0–4, precompiled library cache, and all 31 `explain` error codes.
- **Documentation and installer:** Self-hosted GitHub Pages documentation site (`scripts/build_docs.py`, Roboto and Roboto Mono fonts, client-side search, `llms.txt`, and link validation), `install.sh`, `CONTRIBUTING.md`, `SECURITY.md`, `THIRD-PARTY-NOTICES.md`, and GitHub Actions workflows for CI and Pages.
