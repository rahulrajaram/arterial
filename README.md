# arterial

A Common Lisp compiler written in [Blood](https://github.com/anomalyco/blood). The goals are a
near-instant edit loop and answers that are never silently wrong.

It is at an early stage: a reader, macros, and a one-pass native x86-64 compiler for a small
subset of the language. Anything outside that subset is refused with a message. If we know of an exception, where
arterial gives a wrong answer without a message, it is listed under
[Known wrong answers](LIMITS.md#known-wrong-answers) in LIMITS.md.

Sizes, pauses, speed and missing parts are in [LIMITS.md](LIMITS.md).

## Build and run

You need Blood 0.0.24 on Linux x86-64.

    blood build arterial.main -o arterial --lto full
    ./arterial build
    ./arterial run --print-values tests/programs/basics.lisp
    ./arterial eval -p '(format nil "~R" 42)'

`arterial build` makes the library ready-made for that program and keeps it in a cache directory, which takes a fraction of a second. Without it
arterial compiles each function of its library from text when a program first needs it, with the same answers but several times the instructions for a
first `format`, `loop` or `defstruct`. The cache belongs to that program: run `arterial build` again after each build; a cache that does not fit is
ignored. `arterial build -o OUT` (or `--precompile OUT`) instead writes a copy of the program with the library behind it. `strip` takes that away, and
one that is damaged is refused. `arterial help` lists the commands, and [docs/cli.md](docs/cli.md) describes them, the cache and what the first forms
still do.

Without `--lto full` it builds in about a third of the time and gives the same answers, but runs up to a third
more instructions, and collecting garbage takes about three times as long: Blood 0.0.24 then leaves calls of very small functions in place. `tests/quick.sh` builds that way.

`arterial run FILE`, or just `arterial FILE`, evaluates each form in the file and prints what the program writes. With `--print-values` before the
file it also prints the value or the error of each form on a line of its own; all tests use that. An error ends only
its own form. Reports of errors go to standard error in both cases.
The exit status is 0 if all is well, 1 if any form ended in an error, 2 for bad usage, an unreadable file or output that
cannot be written, and 3 if the program needs something arterial does not support. That stops the program, and counts even after errors.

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
  `--diagnostics OUT` also writes it to a file as JSON, and `arterial --explain CODE` says what a code means. See `spec/reports.md`.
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
  registered. A whole-component `*` wildcard in a logical name or type is supported; partial wildcard words and
  wildcard directory components in translation targets are refused. Physical inputs are returned unchanged.
  Filesystem operations, logical inputs to `merge-pathnames`, and logical inputs to
  `enough-namestring` remain refused. `pathname-match-p` compares logical pathnames only when both use the same
  registered host. `make-pathname` accepts a registered logical `:host`, inherits logical host and components from
  logical `:defaults`, and inherits the logical host when `*default-pathname-defaults*` is dynamically bound (other
  dynamic-default components are not inherited). An explicit host overrides a logical default host and keeps its
  components. A slash inside a logical namestring signals `parse-error`. `make-pathname` without `:defaults` supplies no
  path components. Local physical host and device components are `nil`. Common case exchanges all-uppercase and
  all-lowercase components and preserves mixed case.
- A copying garbage collector. Up to 1 GiB can be live, and a program can use up to 500,000 symbols.
- Standard names that are missing are refused by name. Forms may nest 1,000 deep.
- Packages: all functions and macros of the standard's chapter 11, names with `:` and `::`, and `*package*`.
- `defstruct` with the options `:constructor`, `:copier`, `:predicate` and `:conc-name`; a slot takes only what its `:type` allows. `typecase` and `etypecase`.
- `first`, `rest`, `equal`, `mapcar`, `reduce`, and `error`.
- `eval`, with exits, handlers and all values through it. Macro functions can do anything other functions can.
- `compile` of a lambda expression, or of a name with or without a new definition, also for a macro. `macro-function`, also with `setf`.
- `read-from-string`, for the syntax that a file can have. A mistake in the text is a `reader-error` or an `end-of-file`.
- `#+` and `#-` with `*features*`, which holds `:arterial`, `:common-lisp`, `:x86-64`, `:linux` and `:unix` at first. It has no `:ansi-cl`, as much of
  the standard is missing. Comments in `#|...|#`, which nest. Integers in other bases: `#b`, `#o`, `#x` and `#36r`.
- `fboundp`, `fmakunbound`, and `symbol-function` and `fdefinition`, also with `setf`; not for macros, special operators and names like `(setf car)`.
- functions as values: `function` or `#'`, `lambda`, `funcall`, `apply`, and closures; `flet` and `labels`;
  `return-from` and `go` out of closures, `catch`, `throw` and `unwind-protect`. Cleanups also run after an error that ends a top-level form
- Special variables: `defvar`, `defparameter`, `defconstant`, `progv`, `symbol-value`, `set`, `boundp`, `makunbound`; `declaim`, `proclaim`,
  `locally` and `declare`. Of the declarations only `special` has an effect (see KNOWN-DIFFERENCES.md).

- Output to the terminal and to strings: `format` with most of its directives, `princ`, `print`, `write-string` and the like.
- Hash tables, conditions (`define-condition`, `handler-case`, `handler-bind`, `restart-case`), `setf`,
  `push`, `pop`, `incf` and the like of variables, conses, slots, `getf` and `gethash`, `format`, `intern`, `eval-when`, and `loop`.

Not yet: CLOS, input, files, `load`,
threads and compiled files. `spec/symbols.tsv` lists every standard name.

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

Blood 0.0.22 accepts these, in every kind of build, but the result is not what the code says. `blood check` is silent.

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

## License

MIT. See [LICENSE](LICENSE).
