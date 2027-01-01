# Compatibility & limits

Use this page to decide whether Arterial fits your application, which libraries have been tested, what limits apply, and what to rerun for your workload.

## What Arterial supports

- **Platform:** Linux on x86-64 only.
- **Compiler build prerequisite:** Blood 0.0.30 (exact version).
- **Language and runtime:** Most of [ANSI Common Lisp](https://www.lispworks.com/documentation/HyperSpec/Front/index.htm) (ANSI INCITS 226-1994 / Common Lisp HyperSpec), plus CLOS/AMOP, ASDF/UIOP, Gray streams, OS threads with locks and condition variables, weak references and finalizers, CFFI (via `libffi`), TCP/UDP, OpenSSL TLS 1.2–1.3, Linux `epoll`, and Linux `io_uring`.
- **Standard features (`*features*`):** `:arterial`, `:common-lisp`, `:x86-64`, `:linux`, `:unix`, `:asdf`, `:asdf2`, `:asdf3`, `:asdf3.1`, `:asdf3.2`, `:asdf3.3`. `:ansi-cl` is omitted while parts of the standard remain partial.
- **License:** MIT ([LICENSE](../../LICENSE)).

## What has been tested

Four separate checks measure different parts of compatibility. Do not treat one as a substitute for another.

| Check | Result | Measured | What it tells you |
| --- | --- | --- | --- |
| Symbol roles (`spec/symbols.tsv`) | 995 supported, 16 partial, 1 refused (of 1,012) | 2026-12-30 (pre-`io_uring`) | Individual standard operator and variable roles. |
| ANSI Common Lisp test suite | 21,943 / 21,953 passed (0 refused, 0 crashed) | 2026-12-30 (pre-`io_uring`) | Broad conformance across standard forms. |
| 50-library corpus load test | 34 loaded unpatched, 16 loaded with overlays | 2026-12-30 (pre-`io_uring`) | Whether a system compiles and loads into Arterial. |
| Upstream library test suites | 12 suites listed below | Various | Whether the library's own tests pass at runtime. |

> [!NOTE] The full ANSI Common Lisp test suite and 50-library corpus load test were last run on 2026-12-30 before the final `io_uring` networking additions. Subsequent networking changes passed targeted test suites and release unit tests, but the full ANSI and overlay runs have not yet been repeated afterward.

### What you should rerun for your application

1. Load your ASDF system and dependencies on the exact Arterial binary you plan to deploy.
2. Run your application's own test suite under Arterial, including error paths and concurrent workloads if you use threads.
3. Check whether any dependency relies on one of the overlays or limitations listed below.

## Key limitations

See [LIMITS.md](../../LIMITS.md) for the complete mechanically checked list. Two limits are especially important for long-running processes:

- **Compiled code buffer (256 MiB):** Holds roughly 1–2 million small function definitions or about 900,000 calls to `compile`. In single-threaded mode, garbage collection reclaims replaced definitions and unreferenced `compile`/`eval` code units between top-level forms. Reclamation is deferred inside a running top-level form, during compilation or image recording, and in multi-threaded mode.
- **Live heap (1 GiB semispace, 2 GiB reserved):** Exhausting the heap raises `HEAP-EXHAUSTED`, which cannot be handled by a Lisp error handler.

## Known issues

- **Unhandled error in deep `let*`/`flet`/`tagbody` (affected release: `0.0.1`):** An unhandled `(error ...)` raised inside a deep `let*`, `flet`, or `tagbody` block can crash with `SIGSEGV addr=0xb` instead of printing a `simple-error` report. **Workaround:** wrap the body in `handler-case`.

## Exports compared to SBCL 2.7.0

- **`COMMON-LISP`:** 978 vs 978.
- **`GRAY`:** 36 vs 32 (`SB-GRAY`).
- **`MOP`:** 54 vs 102 (`SB-MOP`).
- **`ARTERIAL` extensions:** 106 (threads, locks, condition variables, weak references, finalizers, CFFI, TCP/UDP/TLS, `epoll`, `io_uring`, `:reuseport`, call limits, ASDF/UIOP) vs [SBCL 2.7.0](https://sourceforge.net/projects/sbcl/files/sbcl/2.7.0/) `SB-THREAD` (63) and `SB-BSD-SOCKETS` (79) contribs.
- **`NIL`-element strings:** Per the [Common Lisp HyperSpec](https://www.lispworks.com/documentation/HyperSpec/Front/index.htm) (CLHS), Arterial returns `T` for `(stringp (make-array 0 :element-type nil))`. SBCL 2.7.0 returns `NIL`.

## Remaining ANSI test failures {#remaining-ansi-failures}

All 10 remaining ANSI failures match the CLHS or SBCL:

- **`LOOP.1.40`–`43` (4 tests):** final loop variable value matches SBCL.
- **`FORMAT.F.5`, `FORMAT.F.8`, `FORMAT.F.45`, `FORMATTER.F.45` (4 tests):** float formatting matches CLHS 22.3.3.1 and SBCL.
- **`PATHNAME-MATCH-P.4` (1 test):** `(:relative)` normalization per CLHS 19.2.2.4.3.
- **`TYPE-OF.1` (1 test):** strict built-in naming (`TYPE-OF.1-RELAXED` passes).

## Tested libraries

**Loaded systems (34 unpatched, 16 with overlays):** includes `hunchentoot`, `flexi-streams`, `serapeum`, `babel`, `quri`, `ironclad`, `fset`, `bordeaux-threads`, `sxql`, `log4cl`, `yason`, `optima`, `cl-fad`, `trivial-features`, `trivial-gray-streams`, and `trivial-garbage`.

**Upstream test suites verified passing:** `flexi-streams-test` (9/9 sections, 4,413/4,413 checks), `cl-cookie-test` (12/12 tests, 112/112 assertions), `cl-ppcre`, `cl-sqlite`, `cl-str`, `cl-yacc`, `com.inuoe.jzon`, `esrap`, `fset`, `lparallel`, `parse-number`, and `split-sequence`.

## Detailed reference

- [LIMITS.md](../../LIMITS.md) — size limits, pause measurements, and everyday refused forms (checked by `tests/limits.py`).
- [KNOWN-DIFFERENCES.md](../../KNOWN-DIFFERENCES.md) — places where the standard allows alternatives or Arterial intentionally differs.
- [reports.md](../../spec/reports.md) — error report and JSONL diagnostics specification.
