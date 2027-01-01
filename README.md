<p align="left">
  <img src="docs/_assets/arterial-logo.svg" alt="Arterial — The Sentinel" width="155" height="155">
</p>

# arterial

A native x86-64 Common Lisp compiler written in [Blood](https://github.com/anomalyco/blood). The goals are a near-instant edit loop and **answers that are never silently wrong**.

**[Documentation site](https://rahulrajaram.github.io/arterial/)** · [Getting started](docs/getting-started.md) · [Benchmarks vs SBCL](docs/guides/benchmarks.md) · [Testing strategy](docs/guides/testing-strategy.md) · [Automation and diagnostics](docs/guides/agents.md) · [CLI reference](docs/cli.md)

> [!WARNING]
> Arterial is early pre-alpha software (0.0.2) and will change significantly, with no backward compatibility guarantees before 1.0. It is built in [Blood](https://github.com/anomalyco/blood), which is also pre-1.0. Arterial is not a sandbox and has documented [known issues](docs/reference/compatibility.md#known-issues) and [limits](LIMITS.md). For execution boundaries and vulnerability reporting, see [SECURITY.md](SECURITY.md).

A native x86-64 reader, macro expander, and compiler covering most of ANSI Common Lisp (plus CLOS/AMOP, files, streams, Gray streams, ASDF/FASLs, OS threads, FFI callbacks, and TCP/UDP/TLS). Anything outside what is supported stops with an explicit refusal (exit `3`). If we know of an exception, where arterial gives a wrong answer without a message, it is listed under [Known wrong answers](LIMITS.md#known-wrong-answers) in LIMITS.md.

## Highlights (Linux x86-64 vs [SBCL 2.7.0](https://sourceforge.net/projects/sbcl/files/sbcl/2.7.0/))

| Metric | Arterial | SBCL 2.7.0 | Notes |
| --- | ---: | ---: | --- |
| HTTP/1.1 keep-alive (8 workers, depth 1) | **626,668 req/s** | 607,406 req/s | Lock-free Linux `io_uring` (depth 16: 9.65M req/s, 38.9 MB RSS) |
| Eight-thread stop-the-world GC pause | **0.87 ms** | 8.79 ms | 15 forced collections under 8 allocating threads (0.10x) |
| Cold-load and run CL-PPCRE | **167.8 ms** | 1,913.5 ms | Compile + load + `ALL-MATCHES` (0.09x; Arterial compiles in memory) |
| Octet-vector loop | **2.4 ms** | 58.6 ms | Specialized `RAW_OCTETS` SSE2 loop (0.04x) |
| Double-float loop | **84.6 ms** | 162.0 ms | Portable default-safety CL with guarded unboxed SSE2 (0.52x) |
| Fixnum loop | **141.5 ms** | 282.0 ms | 50M iterations (0.50x) |
| [ANSI Common Lisp](https://www.lispworks.com/documentation/HyperSpec/Front/index.htm) test suite | **21,943 / 21,953** | — | 0 refused, 0 crashed, 10 confirmed non-bugs |
| Common Lisp library corpus | **50 / 50** | — | 34 unpatched + 16 with overlays (incl. Hunchentoot, Serapeum, FSet) |

Full charts, 6-way HTTP server comparison, and methodology are in [Benchmarks vs SBCL 2.7.0](docs/guides/benchmarks.md). Sizes, pauses, and missing parts are in [LIMITS.md](LIMITS.md).

## Install or build

Install release `0.0.2` on Linux x86-64:

```sh
# Installs arterial to ~/.local/bin (set ARTERIAL_BASE to override)
curl -fsSL https://rahulrajaram.github.io/arterial/install.sh | sh

# Run a bold, blinking hello-world program from standard input
echo '(format t "~C[1;5;32mHello, world!~C[0m~%" #\Escape #\Escape)' | arterial run -
```

Or build from source with Blood 0.0.30 on Linux x86-64:

    blood build arterial.main -o arterial --lto full
    install -Dm755 arterial ~/.local/bin/arterial
    arterial build
    arterial run --print-values tests/programs/basics.lisp
    arterial eval -p '(format nil "~R" 42)'

`arterial build` makes the library ready-made for that program and keeps it in a cache directory, which takes a fraction of a second. Without it
arterial compiles each function of its library from text when a program first needs it, with the same answers but several times the instructions for a
first `format`, `loop` or `defstruct`. The cache belongs to that program: run `arterial build` again after each build; a cache that does not fit is
ignored. `arterial build -o OUT` (or `--precompile OUT`) instead writes a copy of the program with the library behind it. `strip` takes that away, and
one that is damaged is refused. `arterial help` lists the commands, and [docs/cli.md](docs/cli.md) describes them, the cache and what the first forms
still do.

Without `--lto full` it builds in about a third of the time and gives the same answers, but runs up to a third
more instructions, and collecting garbage takes about three times as long: Blood 0.0.30 then leaves calls of very small functions in place. `tests/quick.sh` builds that way.

`arterial run FILE`, or just `arterial FILE`, evaluates each form in the file and prints what the program writes. With `--print-values` before the
file it also prints the value or the error of each form on a line of its own; all tests use that. An error ends only
its own form. Reports of errors go to standard error in both cases.
The exit status is 0 if all is well, 1 if any form ended in an error, 2 for bad usage, an unreadable file or output that
cannot be written, 3 if the program needs something arterial does not support (stops the program, and counts even after errors), and 4 if `--max-calls N` is exceeded.

## What works

- Arrays of rank 0 through 63. A displaced array shares its target's elements in row-major order.
  For example, if `v` is a vector of four elements, `(make-array '(1 2) :displaced-to v :displaced-index-offset 1)`
  shares the middle two. Changing either array changes what the other sees.
  General vectors, strings and bit vectors can also be displaced, with or without a fill pointer.
  When `adjust-array` moves an adjustable array to a new target, its existing views follow it.
  Omitting `:displaced-to` detaches the array and preserves the common coordinates unless new contents
  are supplied. Extending a full displaced vector also detaches it. Shrinking below the end of a previous
  nonempty view is refused, even if the view is gone.
- Integers of any size up to 1,048,575 bits: `+`, `-`, `*`, comparisons, printing in any base and `parse-integer`. Symbols, keywords, conses, lists, and backquote. Symbol escapes (`\a`, `|a b|`).
- Characters and strings of any Unicode characters: `char`, `stringp`, `string`, `string-upcase`, and `length` and
  `reverse` of strings. `fill` and `replace` change them.
- `if`, `cond`, `and`, `or`, `when`, `unless`, `let`, `let*`, `setq` on lexical variables, `progn`,
  `block`, `return-from`, `tagbody`, `go`, `dotimes`, `dolist`.
- `defun` and `defmacro` with full lambda lists (`&optional`, `&rest`, `&key`, `&aux`, and nested patterns
  in macros; `&environment` too), and live redefinition.
- Type, arity, undefined-name and division errors, plus heap and stack exhaustion.
- An error or a refusal is reported on standard error with its file, line and column, the source line, the calls that led to it and their arguments.
  `--diagnostics OUT` also writes it to a file as JSONL (with `--diagnostics-restarts` adding active restarts for unhandled errors, and `arterial:with-diagnostic-tag` attaching a tag), `--max-calls N` enforces a compiled-call / loop-edge budget (exit 4), and `arterial --explain CODE` says what a code means. See [spec/reports.md](spec/reports.md).
- Physical pathnames use Unix-style directory separators and the final non-leading dot for the file type.
  `#P"src/main.lisp"`, `pathname`, `parse-namestring`, `make-pathname` and physical `merge-pathnames` work on names
  without opening files. `*default-pathname-defaults*` starts as an empty pathname and can be dynamically bound for
  merges. `enough-namestring` returns a physical pathname string only when merging it back with its defaults preserves
  all pathname components. `pathname-match-p` handles physical whole-component wildcards and `**` directory patterns.
  Neither operation accesses the filesystem.

  Logical hosts have no predefined names; register one with
  `(setf (logical-pathname-translations "HOST") ...)`. Registered logical pathnames use semicolon directory
  separators, uppercase components, and positive numeric or `:NEWEST` versions. Registered translations are
  normalized and applied by `translate-logical-pathname`, including chained logical targets when their hosts are
  registered. A whole-component `*` wildcard (and single-`*` partial wildcard words, `?`, and `[...]` character classes)
  is supported; physical and logical `merge-pathnames` and `enough-namestring` work (logical file streams remain unsupported).
  `pathname-match-p` compares logical pathnames only when both use the same registered host. `make-pathname` accepts a
  registered logical `:host`, inherits logical host and components from logical `:defaults`, and inherits the logical host
  when `*default-pathname-defaults*` is dynamically bound (other dynamic-default components are not inherited). An explicit
  host overrides a logical default host and keeps its components. A slash inside a logical namestring signals `parse-error`.
  `make-pathname` without `:defaults` supplies no path components. Local physical host and device components are `nil`.
  Common case exchanges all-uppercase and all-lowercase components and preserves mixed case.
- A copying garbage collector. Up to 1 GiB can be live. Live symbols grow dynamically into non-moving mmap chunks beyond the initial 256 MiB table (1,200,000+ live symbols tested; unreachable uninterned symbols are reclaimed by GC).
- Standard names that are missing are refused by name. Forms may nest 1,000 deep.
- Packages: all functions and macros of the standard's chapter 11, names with `:` and `::`, and `*package*`.
- `defstruct` with the options `:constructor`, `:copier`, `:predicate` and `:conc-name`; a slot takes only what its `:type` allows. `typecase` and `etypecase`.
- `first`, `rest`, `equal`, `mapcar`, `reduce`, and `error`.
- `eval`, with exits, handlers and all values through it. Macro functions can do anything other functions can.
- `compile` of a lambda expression, or of a name with or without a new definition, also for a macro. `macro-function`, also with `setf`.
- `read-from-string`, for the syntax that a file can have. A mistake in the text is a `reader-error` or an `end-of-file`.
- `#+` and `#-` with `*features*`, which holds `:arterial`, `:common-lisp`, `:x86-64`, `:linux`, `:unix`, `:asdf`, `:asdf2`, `:asdf3`, `:asdf3.1`, `:asdf3.2` and `:asdf3.3` at first. It has no `:ansi-cl`, as parts of
  the standard are still missing or partial. Comments in `#|...|#`, which nest. Integers in other bases: `#b`, `#o`, `#x` and `#36r`.
- `fboundp`, `fmakunbound`, and `symbol-function` and `fdefinition`, also with `setf`, including standard `(setf ...)` functions such as `(setf car)` and mutable structure accessors; not for macros or special operators.
- functions as values: `function` or `#'`, `lambda`, `funcall`, `apply`, and closures; `flet` and `labels`;
  `return-from` and `go` out of closures, `catch`, `throw` and `unwind-protect`. Cleanups also run after an error that ends a top-level form
- Special variables: `defvar`, `defparameter`, `defconstant`, `progv`, `symbol-value`, `set`, `boundp`, `makunbound`; `declaim`, `proclaim`,
  `locally` and `declare`. Of the declarations only `special` has an effect (see KNOWN-DIFFERENCES.md).

- Output to the terminal and to strings: `format` with most of its directives, `princ`, `print`, `write-string` and the like.
- Hash tables, conditions (`define-condition`, `handler-case`, `handler-bind`, `restart-case`), `setf`,
  `push`, `pop`, `incf` and the like of variables, conses, slots, `getf` and `gethash`, `format`, `intern`, `eval-when`, and `loop`.

- CLOS/AMOP: `defclass` (including live redefinition and custom metaclasses), `defgeneric`/`defmethod`, `define-method-combination`, `eql` specializers, and core `mop:` protocols.
- Files, streams, Gray streams (`gray:stream-file-position`, `read`, binary buffered/bulk I/O), `load`, `require`, `compile-file`/FASLs, and ASDF/UIOP.
- Shared-memory OS threads with stop-the-world GC safepoints, locks, recursive locks, condition variables, and thread-local dynamic bindings (via the `ARTERIAL` package).
- FFI with callbacks, TCP/UDP/TLS networking, and specialized `(unsigned-byte 8)` vectors (`RAW_OCTETS`).
- Ecosystem & conformance: 995/1,012 symbol roles supported (16 partial, 1 refused), 21,943/21,953 ANSI CL tests passing (10 confirmed non-bugs, 0 refused/crashed/unrunnable), 50/50 baseline CL corpus systems loadable (34 unpatched, 16 with overlays), and 12 verified real CL library test suites (`cl-ppcre`, `cl-cookie`, `cl-sqlite`, `cl-str`, `cl-yacc`, `com.inuoe.jzon`, `esrap`, `flexi-streams`, `fset`, `lparallel`, `parse-number`, `split-sequence`). `spec/symbols.tsv` lists every standard name. See [Compatibility & limits](docs/reference/compatibility.md).

## Test

    tests/quick.sh            # after every edit: builds, and runs all but ansi.sh at a reduced size, in about 10 s
    blood test src pkg/x64 pkg/execmem
    tests/compare.sh          # needs SBCL; set SBCL=/path/to/sbcl if it is not on PATH
    tests/standard.sh         # answers taken from the language definition; no SBCL needed
    tests/symbols.sh          # arterial does what spec/symbols.tsv says; no SBCL needed
    tests/function-values.sh  # functions passed around as values; SBCL only runs the generator
    tests/grammar.sh          # tokens, lambda lists and operators from spec/; SBCL only runs the generator
    tests/stress.sh PROGRAM   # all of the above with a collection at every allocation, each one checked;
                              # PROGRAM comes from: blood build arterial_stress.main -o PROGRAM --lto full
    tests/classes.sh          # the standard classes and what each is below, from spec/classes.tsv; no SBCL needed
    tests/values.sh           # which forms pass on multiple values, from spec/values.tsv; no SBCL needed
    tests/output.sh           # what the program writes, where, and its exit status
    tests/cli.sh              # the commands against the first forms, and the cached ready-made library
    tests/image.py            # every program of these checks gives the same with and without the ready-made library; needs Python
    tests/reports.py          # error reports with lines and backtraces, from tests/reports.cases; needs Python
    tests/prelude_parens.py   # balanced parens and single top-level form for all 1,425 LIBRARY entries; needs Python
    tests/stores.py           # every store into an object goes through one function; reads the sources, needs Python
    tests/messages.py         # that error messages are true and their advice works, over many calls; needs Python
    tests/numbers.py          # that no two constants of a family have the same number; needs Python
    tests/kinds.py            # that CLASS-OF, TYPE-OF and TYPEP agree for an object of every kind; reads the sources, needs Python
    tests/limits.py           # the sizes in LIMITS.md, at the limit and beyond; needs Python and 4 GiB of memory
    tests/ansi.sh             # the ANSI suite; needs SBCL, and ANSI_TEST=/path/to/ansi-test

A script that lacks a tool it needs prints SKIP and exits 77. That is not a pass.

`compare.sh` runs `tests/programs` and freshly generated random programs through both arterial and
SBCL, and fails on any difference. `tests/compare.sh 100 300` runs 100 seeds of 300 forms.

## Forms to avoid in Blood code

Blood 0.0.22 accepted these (and we still avoid them on Blood 0.0.30), in every kind of build, without `blood check` warning.

| Don't write | What happens | Write | Upstream |
| --- | --- | --- | --- |
| `f(v, g(mut v))`, `v` being a `Vec`, a `str` or a struct that owns memory | `f` sees `v` after `g` changed it | `let n = g(mut v)` first, or pass `v.clone()` | [#917](https://github.com/anomalyco/blood/issues/917) |
| `x += f(mut x)`, also for a field or an element | what `f` wrote to `x` is lost | `let n = f(mut x)`, then `x += n` | [#1215](https://github.com/anomalyco/blood/issues/1215) |
| `f({ => v.len() }, g(mut v))`, `f` being `@inline` | the closure sees the changed `v` | `let n = g(mut v)` first | [#1765](https://github.com/anomalyco/blood/issues/1765) |

`v.push(g(mut v))` is fine: a method takes its receiver after its arguments. `let p = v[i]` is a copy as soon as `p` is
changed; write `v[i].x = 1` to change the element.

## Layout

| Path | Contents |
| --- | --- |
| `src/reader.blood` | Text to Lisp data |
| `src/conditionals.blood` | `#+` and `#-`, reading over what they leave out, and comments in `#|...|#` |
| `src/cli.blood` | What a command line asks for; `src/main.blood` carries it out |
| `src/image.blood` | The library ready-made: what `--precompile` writes, and installing a definition from it |
| `src/ready_cache.blood` | The ready-made library kept in a cache directory by `arterial build`, and how a run knows it fits |
| `src/functions.blood` | The function of a symbol as a value |
| `src/reading.blood` | `read-from-string` |
| `src/read_structure.blood` | `#S(...)` in the reader |
| `src/lambda_list.blood` | Lambda lists, and the core forms they turn into |
| `src/standard.blood` | The names Common Lisp defines |
| `src/tree.blood` | Lisp data to a tree, with macros expanded and names resolved |
| `src/output.blood` | What a program writes to standard output and to the error output, and the buffer |
| `src/signals.blood` | The handler that writes the buffer when a signal ends the program |
| `src/setf.blood` | Places: what SETF, PUSH, POP and the like store into |
| `src/compile.blood` | The tree to machine code |
| `src/entries.blood` | Running and leaving code: top-level forms, `eval` and macro functions |
| `src/asm.blood` | Register conventions and the runtime entry stubs |
| `src/object.blood` | How values and objects are laid out |
| `src/heap.blood` | Where they live: the heap, the symbol space and the constant table |
| `src/collect.blood` | The copying garbage collector |
| `src/verify.blood` | Its checks, for stress mode |
| `src/prelude.blood` | Standard functions and macros written in Lisp |
| `spec` | What the language definition requires, as data, and what arterial supports |
| `pkg/x64` | x86-64 assembler, usable on its own |
| `pkg/execmem` | Memory for generated code, usable on its own |

## Project docs and license

- [Documentation site](https://rahulrajaram.github.io/arterial/) (build locally with `python3 scripts/build_docs.py`)
- [Contributing](CONTRIBUTING.md) · [Security policy](SECURITY.md) · [Changelog](CHANGELOG.md) · [Third-party notices](THIRD-PARTY-NOTICES.md)
- MIT License. See [LICENSE](LICENSE).
