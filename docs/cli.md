# CLI reference

Complete reference for the `arterial` command line, verified against `src/cli.blood`, `src/explain.blood`, and `src/ready_cache.blood`.

## Synopsis

```usage caption="Subcommands"
arterial run [-p] [-d OUT] [--max-calls N] [--diagnostics-restarts] FILE|-
arterial eval [-p] [-d OUT] [--max-calls N] [--diagnostics-restarts] EXPR
arterial check [-d OUT] FILE|-
arterial explain CODE
arterial build [-o OUT]
arterial help
```

Options appear before `FILE`, `-`, or `EXPR`. Use `--` to end option parsing when a filename or expression begins with `-`. A report names standard input `<stdin>` and an inline expression `<eval>`.

## Commands

### `run` {#cmd-run}

Evaluates each top-level form in `FILE` (or standard input when `FILE` is `-`) in order. An error stops only its own form and execution continues to the next form, exiting `1` at the end.

```sh caption="Run a file and print form values"
arterial run -p tests/programs/basics.lisp
```

### `eval` {#cmd-eval}

Evaluates all forms in the `EXPR` string (equivalent to the legacy `-e EXPR` flag).

```sh caption="Evaluate inline Lisp"
arterial eval -p '(+ 1 2 3)'
```

### `check` {#cmd-check}

Reads every form in `FILE` or `-` as `run` would and reports syntax errors and unsupported reader notations with the same diagnostics and exit codes. Only top-level `in-package` and `defpackage` forms execute (because they alter how subsequent tokens are read). Macros are not expanded and user-defined reader macros are not invoked.

### `explain` {#cmd-explain}

Prints a plain-language explanation of an error `CODE` (equivalent to `--explain CODE`). Exits `0` if known, `2` if unknown. See [Error codes](#error-codes) below for all 31 codes.

### `build` {#cmd-build}

Precompiles Arterial's standard library for faster startup:

- `arterial build` writes `ready-<size>-<shape>.image` to the cache directory and prints its path. Later runs of that exact binary use it automatically.
- `arterial build -o OUT` (also `--output OUT` or legacy `--precompile OUT`) writes a copy of the binary with the precompiled library appended to `OUT`. It ignores `ARTERIAL_CACHE` and does not require a cache directory at build time or runtime. Do not run `strip` on `OUT`. `strip` removes the trailer.

### `help` {#cmd-help}

Prints the built-in usage summary to standard output (also `--help` and `-h`).

## Options

| Option | Effect | Default |
| --- | --- | --- |
| `-p`, `--print-values` | Also print the value (or `ERROR TYPE`) of each top-level form to stdout. | off |
| `-d`, `--diagnostics OUT` | Write structured JSONL diagnostics records to `OUT` alongside stderr text reports. | none |
| `--max-calls N` | Stop with exit `4` after `N` compiled calls or backward loop edges (`1 <= N < 2^64 - 1`). | unlimited |
| `--diagnostics-restarts` | With `--diagnostics`, include active restarts in JSONL records for unhandled errors. | off |
| `--` | Treat the next word as `FILE` or `EXPR`, even if it starts with `-`. | — |

## Legacy first forms

For backward compatibility, the original invocations remain unchanged in output, errors, and exit status:

- `arterial [--print-values] [--diagnostics OUT] FILE`
- `arterial -e EXPR`
- `arterial --explain CODE`
- `arterial --precompile OUT`

A lone command word (for example `arterial run`) runs the file if a file of that name exists in the current directory; otherwise it prints that command's usage line.

## Exit status

| Code | Meaning |
| ---: | --- |
| `0` | All forms succeeded (warnings do not change the exit status). |
| `1` | At least one form signaled an error or text could not be read. |
| `2` | Bad CLI usage, unknown `explain` code, unreadable input, unwritable output, or invalid cache config on `build`. |
| `3` | Program needed an unsupported feature (`refused`; stops immediately, takes precedence over earlier errors). |
| `4` | `--max-calls N` budget exceeded. |

## Environment variables

| Variable | Effect |
| --- | --- |
| `ARTERIAL_CACHE_DIR` | Directory for the ready-made library cache (must be an absolute path). |
| `XDG_CACHE_HOME` | Fallback cache root (`$XDG_CACHE_HOME/arterial`, must be absolute). |
| `HOME` | Final fallback cache root (`$HOME/.cache/arterial`, must be absolute). |
| `ARTERIAL_CACHE=off` | Ignore the ready-made library cache; causes `arterial build` (without `-o`) to exit `2`. |

## Precompiled library cache

Without a cache, Arterial compiles each library function from source on first use. Results are identical, but startup is slower. For a program using `format`, `loop`, and `defstruct`, instruction count drops from 27.9M cold to 10.3M cached or 4.1M with `build -o`.

- Cache files store the binary hash plus device, inode, size, and timestamps (with a 1–2 s settle check) so a rebuilt binary never loads a stale cache.
- Missing, unwritable, damaged, or mismatched cache files are ignored, and Arterial compiles from source instead. A damaged embedded library (`build -o` or `--precompile`) fails with exit status `3`.
- Run `arterial build` again after each rebuild. Old cache files remain on disk until you delete them.

## Error codes {#error-codes}

All 31 stable codes accepted by `arterial explain CODE` (defined in `src/explain.blood`):

| Code | Meaning |
| --- | --- |
| `condition` | Program signaled a condition with `ERROR` or `CERROR` and no handler took it. |
| `control-error` | `THROW` missed a `CATCH`, `RETURN-FROM`/`GO` left an ended frame, or missing restart. |
| `division-by-zero` | Divisor was `0`. |
| `end-of-file` | Input ended inside a form, string, or symbol name (often a missing `)`). |
| `floating-point-overflow` | Float result exceeded the largest representable value (no infinity). |
| `floating-point-underflow` | Nonzero `EXP`/`EXPT` result rounded to zero (signaled at `SAFETY 3`). |
| `output` | Stdout accepted no more bytes (disk full or closed stream). |
| `package-error` | Package missing or operation disallowed. |
| `program-error` | Invalid Lisp form or call. |
| `program-error/argument-count` | Wrong number of arguments or dangling keyword. |
| `program-error/no-block` | `RETURN`/`RETURN-FROM` targeted a block not lexically enclosing it. |
| `program-error/not-a-function` | Head of a call is not a function, macro, special operator, or `LAMBDA`. |
| `program-error/standard-name` | Attempted redefinition of a standard Common Lisp name (CLHS 11.1.2.1.2). |
| `program-error/unknown-key` | Keyword argument not accepted by the callee's `&key` parameters. |
| `reader` | Unsupported reader notation (refusal; stops reading). |
| `reader-error` | Invalid Lisp syntax in program text or `READ-FROM-STRING`. |
| `reader-error/comma` | Comma outside a backquote template. |
| `reader-error/no-package` | Package prefix `A:B` refers to a package that does not exist yet (define/load the package earlier, or fix the typo). |
| `reader-error/not-exported` | `A:B` names an internal symbol (use `A::B` or export it). |
| `reader-error/unmatched` | Extra closing parenthesis with no matching `(`. |
| `refused` | Program uses an unsupported feature (exit `3`). In JSONL, `severity` is `"refused"` and `code` is `""` or `"reader"`. |
| `simple-error` | Program called `ERROR` with a message string. |
| `slot-type` | Constant violates a `DEFSTRUCT` slot's `:type` declaration. |
| `storage-condition/heap` | Live data exceeded heap memory. |
| `storage-condition/stack` | Call stack exhausted (check recursion base case). |
| `type-error` | Operation received a value of the wrong type. |
| `type-error/argument` | Specific call argument had the wrong type. |
| `type-error/nil` | Received `NIL` where a non-nil value was required. |
| `unbound-slot` | Read an unset slot of a condition. |
| `unbound-variable` | Variable referenced without a binding or value. |
| `undefined-function` | Function called before being defined (or macro used before definition). |

For the exact JSONL record schema, stack-frame truncation limits, and warning rules, see [reports.md](../spec/reports.md).
