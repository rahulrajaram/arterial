# Contributing to Arterial

Thanks for helping improve Arterial. The project optimizes for two invariants: a fast edit-run loop and **answers that are never silently wrong**.

## Prerequisites

- Linux on x86-64
- Blood **0.0.24** (exact version; see [Getting started](docs/getting-started.md))
- OpenSSL (`libssl`, `libcrypto`) and `libffi` development libraries
- Python 3.9+ (for static invariant checks and building documentation)
- Optional: SBCL (for differential checks and benchmarks) and `ansi-test` (for ANSI CL conformance)

## Before opening a pull request

1. Run the fast static checks first (under 1 second total):

   ```sh
   python3 tests/prelude_parens.py
   python3 tests/numbers.py
   python3 tests/stores.py
   ```

2. Run `blood check` and the smallest focused unit-test set covering your change:

   ```sh
   blood check
   blood test src/<area>_tests.blood --release
   ```

3. For changes to compiler, reader, GC, or standard library behavior, build with `--lto full` and run the relevant scripts in `tests/`:

   ```sh
   blood build arterial.main -o /tmp/arterial --lto full
   tests/standard.sh
   tests/symbols.sh
   tests/image.py
   ```

4. If you change documentation under `docs/`, rebuild the static site and verify internal links:

   ```sh
   python3 scripts/build_docs.py
   ```

## Coding notes

- **Blood sharp edges:** Avoid `f(v, g(mut v))`, `x += f(mut x)`, and inline capture mutation patterns listed in [README.md](README.md#forms-to-avoid-in-blood-code).
- **Heap writes:** Every heap store goes through `set_cell` or `emit_set`. `tests/stores.py` enforces this mechanically.
- **Constants:** Numeric tag and slot families are checked for collisions by `tests/numbers.py`.
- **Prelude Lisp definitions:** Every entry in `src/prelude.blood` must be a single balanced form with no trailing input (`tests/prelude_parens.py` checks all entries in ~0.2 s).
- **Performance claims:** Report median-of-3 timings from the same machine and commit, alongside the SBCL baseline. Do not commit generated benchmark artifacts or temporary logs.
- **No silent regressions:** A change that passes tests but introduces a wrong answer without an error or refusal is a release blocker.
