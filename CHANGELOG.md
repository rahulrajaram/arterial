# Changelog

Notable milestones for Arterial Common Lisp on Linux x86-64.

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
