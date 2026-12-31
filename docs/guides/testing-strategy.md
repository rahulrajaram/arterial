# Testing strategy

Start with the fast local loop, then run the suites that cover the area you changed. Release checkpoints run the full set including `--lto full` and ANSI conformance.

> [!NOTE] Scripts that need an optional tool (such as SBCL or `ansi-test`) print `SKIP` and exit `77` when that tool is missing. A skip does not count as a pass.

## Quick loop (~10 seconds)

For normal development, run:

```sh caption="Run quick checks"
tests/quick.sh
```

`tests/quick.sh` runs the static source checks first, then skips `--lto full` and `tests/ansi.sh` for fast feedback. Finish compiler, garbage-collector, reader, or standard-library changes with a `--lto full` build and the matching suites below.

### Which suites to run

| Area changed | Suites to run |
| --- | --- |
| Embedded standard library (`src/prelude.blood`) | `tests/prelude_parens.py`, `tests/standard.sh`, `tests/symbols.sh`, affected unit tests |
| Compiler or x86-64 codegen | `tests/numbers.py`, `tests/stores.py`, `tests/memory-map.sh`, `tests/compare.sh`, `tests/stress.sh` |
| GC, heap, or threads | `tests/stores.py`, `tests/stress.sh`, `c/threads_shim.c` sanitizers (ASan/UBSan/TSan) |
| CLI, errors, or cache | `tests/cli.sh`, `tests/status.sh`, `tests/output.sh`, `tests/reports.py`, `tests/image.py` |
| Networking (`epoll`, `io_uring`, TLS) | `blood test src/net_tests.blood --release` and loopback benchmarks |
| Before a release | Full `--lto full` build, all unit tests, `tests/ansi.sh`, and 50-library corpus load test |

## Static checks (under 1 second)

| Script | Check | Runtime |
| --- | --- | ---: |
| `tests/prelude_parens.py` | Verifies all 1,431 embedded Lisp definitions in `src/prelude.blood` have balanced syntax and exactly one top-level form. | ~0.2 s |
| `tests/numbers.py` | Confirms no duplicate numeric constants exist within any tag, kind, slot, or error family (377 constants). | ~0.2 s |
| `tests/stores.py` | Requires every heap write to go through `set_cell` or `emit_set` (604 sites, with explicit allowlisted constructors). | ~0.6 s |
| `tests/kinds.py` | Checks that `CLASS-OF`, `TYPE-OF`, and `TYPEP` agree for every runtime kind. | ~0.2 s |

## Modifying Arterial's Blood source

1. Run `python3 tests/prelude_parens.py && python3 tests/numbers.py && python3 tests/stores.py` before compiling.
2. Avoid the three Blood evaluation-order hazards in [README.md](../../README.md#forms-to-avoid-in-blood-code).
3. Run `blood check` and the smallest relevant `blood test` selection before building with `--lto full`.
4. Do not commit benchmark JSON files, logs, or cache directories.

## Unit and property tests

```sh caption="Run release unit tests"
blood test src pkg/x64 pkg/execmem --release
```

On release `0.0.1`, all Blood release unit tests pass (898/898 measured at freeze, plus subsequent `io_uring` tests).

## Specification matrices

| Script | Source | Result |
| --- | --- | --- |
| `tests/symbols.sh` | `spec/symbols.tsv` (978 CL symbols, 1,012 roles) | 995 supported, 16 partial, 1 refused |
| `tests/classes.sh` | `spec/classes.tsv` | 75/75 exact |
| `tests/values.sh` | `spec/values.tsv` | 248/248 right, 0 wrong |
| `tests/function-values.sh` | `spec/calls.lisp` | 1,000/1,000 exact |
| `tests/standard.sh` | `tests/standard.cases` | 1,274 pass, 0 unexpected |
| `tests/grammar.sh` | `spec/tokens.lisp`, `spec/lambda-lists.lisp`, `spec/forms.lisp` | 3,545/3,545 exact |

## CLI, diagnostics, cache, and memory-map checks

| Script | Coverage | Result |
| --- | --- | --- |
| `tests/memory-map.sh` | Confirms no mapped region is both writable and executable (`W^X`). | ok |
| `tests/files.sh` | FIFO poll/EOF and stream edge cases. | ok |
| `tests/status.sh` | Exit codes 0–4 across 18 runs and refusal notes. | ok |
| `tests/output.sh` | Stdout/stderr separation and formatting across 77 checks. | 77/77, 0 wrong |
| `tests/cli.sh` | Subcommands, legacy forms, cache identity, corruption, and fallback. | 35/35, 0 wrong |
| `tests/reports.py` | Error reports, carets, frames, and advice against `tests/reports.cases`. | 276 right, 42 advice followed, 0 wrong |
| `tests/messages.py` | Verifies error message accuracy and help advice. | ok |
| `tests/image.py` | Confirms identical output with and without the precompiled library. | 1,419/1,419 exact |
| `tests/limits.py` | Tests at and one step past every limit in `LIMITS.md` (needs 4 GiB RAM). | 146/146, 0 failures |

## Differential tests, stress GC, and ANSI conformance

- **Differential tests (`tests/compare.sh 100 300`):** generates random valid Lisp programs from `tests/fuzz.lisp`, compares Arterial and [SBCL](https://www.sbcl.org/), and fails on any mismatch. A 12-way sweep passed 14,400/14,400 comparisons (0 diffs).
- **Stress GC (`tests/stress.sh`):** build `blood build arterial_stress.main -o /tmp/arterial-stress --lto full` and run `tests/stress.sh /tmp/arterial-stress`. Triggers a full collection and heap check (`src/verify.blood`) on every allocation.
- **ANSI suite (`tests/ansi.sh`):** `ANSI_TEST=/path/to/ansi-test SBCL=/path/to/sbcl tests/ansi.sh` against the [ANSI Common Lisp](https://www.lispworks.com/documentation/HyperSpec/Front/index.htm) conformance suite. Last full run (2026-12-30, before the final `io_uring` networking additions): 21,943/21,953 passed (0 refused, 0 crashed, 0 unrunnable). See [Remaining ANSI failures](../reference/compatibility.md#remaining-ansi-failures). Subsequent networking changes passed targeted suites; the full ANSI and 50-library corpus runs have not yet been repeated afterward.
- **Sanitizers and soak:** `c/threads_shim.c` harnesses run under ASan, UBSan, and TSan with `halt_on_error=1`. A concurrency soak passed 4,800/4,800 HTTPS+SQLite requests past the 4,096-thread lifetime cap.
