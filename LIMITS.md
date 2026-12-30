# Limits

What arterial can't do, or not well, at this revision. Answers that differ from other compilers are in [KNOWN-DIFFERENCES.md](KNOWN-DIFFERENCES.md).
`tests/limits.py` checks what is marked ✓: for a size, one program at the limit and one beyond it.

How a limit shows:
- **Refused:** the program stops with a message on standard error and exit status 3. No handler can catch it, and nothing wrong is returned.
- **Error:** the form ends with a Lisp error and a report, and the next form runs. The exit status at the end is 1 ✓.

What a program writes to standard output waits in a buffer of 64 KiB while its own code runs. It is written before a report, at the end of each
top-level form, by `finish-output` and `force-output`, for each line on a terminal, and also when the program fails or a signal ends it. The last text, at most 64 KiB, is lost only
- if the signal is KILL, which no program can handle, or a real-time signal;
- if a signal ends the program and the reader of a pipe or terminal does not take the text within two seconds in all; then the exit status is that of KILL. The first process of a container is not
  ended so: it waits until the text is taken, or the container is stopped by force;
- if a signal ends the program and the system gives it no timer for that limit;
- if a signal comes just while the program itself writes the buffer: then what is not yet written is lost, rather than some of it written twice;
- if arterial itself breaks (`blood trap`) while it makes the text of a number, a name or a string.

If standard output is closed when the program starts (`>&-`), what it writes there goes nowhere ✓, without an error: Blood gives a closed standard input or output `/dev/null`, so that no file opened later takes its number.
Output that fails for another reason, such as a full disk, ends the program with exit status 2.

## Sizes

| Limit | Beyond it | Why, and a way round |
| --- | --- | --- |
| 1 GiB of live data ✓, about 67 million conses | error `HEAP-EXHAUSTED` | Fixed size of the heap. The collector copies, so up to 2 GiB of memory can be in use. No setting yet. |
| 64 MiB of stack: about 2 million nested calls of a small function ✓ | error `STACK-EXHAUSTED` | Fixed size. A fixed-arity `defun` or `labels` function calling itself in strict tail position (with no dynamic bindings, `unwind-protect`, `catch`, exit-capturing `block`, or `&optional`/`&rest`/`&key` parameters) runs as a loop without growing the stack; other calls keep taking stack, so that error reports stay complete. |
| Live symbols: dynamically growable, bounded by available memory (1,200,000+ live symbols ✓) | refused if out of memory | First 256 MiB stays adjacent to generated code (RIP-relative); overflow spills into on-demand 64 MiB non-moving mmap chunks using 64-bit immediates. Unreachable uninterned symbols from `gensym` and `make-symbol` are reclaimed by GC on a non-moving free list; interned, pinned, and reachable symbols are never freed. A single symbol name must be under 256 MiB. |
| 256 MiB of compiled code: between 1 and 2 million definitions of one small function ✓, or about 900,000 calls of `compile` ✓ | refused | Between top-level forms in single-threaded mode, garbage collection reclaims replaced definitions and unreferenced `compile`/`eval` code units into a coalescing free list (and trims trailing dead constant slots). Reclamation is deferred while a single top-level form is running (`waiting`), during compilation/image recording, and in multi-threaded mode, so a single loop that defines or compiles without end (or runs with worker threads active) still exhausts the 256 MiB buffer. |
| Integers of 1,048,575 bits and a sign, about 315,650 digits ✓ | refused | Printing one that long takes about a second, and multiplying two half as long a tenth of one. |
| 67,108,863 characters in a string ✓ | refused | A string's length has to fit its header. Each character takes 4 bytes. |
| 64 MiB of text for one printed object ✓ | refused | Ends the printing of circular objects. With `--print-values` the value of each form is printed, too: end a form with something short. |
| 8,388,608 entries in a hash table ✓ | refused | Split the table. |
| 1,000 nested parentheses, in the text and again after macros are expanded ✓ | refused | The quote before a list counts as a level. Reading and compiling take stack for each. Lists made while running can be nested 1,000,000 deep. |
| 1,000 lists inside each other in a macro's lambda list ✓ | refused | As for parentheses. Only a program that builds such a list and gives it to `eval` meets this. |
| About 40 places inside each other, as in `(setf (getf (getf x 'a) 'b) 1)` ✓ | refused | Fixed number of variables for the forms that such a place turns into. Take the inner list out first. |
| Comparing two keys of a hash table, or two hash tables by `equalp`, in 134,217,728 steps | refused | Ends the comparison of circular keys ✓. A key whose parts are shared many times over can reach it, too: use a smaller key. |
| 4,000 values that one function holds at once: variables, or arguments of a call ✓ | refused | Keeps each call inside the reserve at the end of the stack. Pass a list instead. |
| 8,191 required parameters ✓ | refused | The most that the processor's return instruction can remove. |
| About 8 million arguments through `apply` ✓ | error `STACK-EXHAUSTED` | They are passed on the stack. Use `reduce`. |
| 64 values from one form ✓ | error `PROGRAM-ERROR` | Fixed space for them. Return a list. |
| 1,000 slots in a structure or condition ✓ | refused | Put data into lists or tables. |
| 4,095 packages, 10 of them arterial's own ✓ | refused | |
| Numbers up to 100,000 as parameters of a `format` directive ✓ | refused | Guards against a slip that fills the memory. |

Where nothing is said about the future, no change is planned.

- **Little memory.** arterial reserves about 3 GiB of address space at the start, although it uses only what it needs. Under a tighter limit (`ulimit -v`) it stops
  with `mmap failed` or `cannot reserve code memory` and status 3. If the machine itself runs out of memory, the system may kill arterial without a message.
- **One very large form.** No memory is reclaimed while a form is being read. A form that doesn't fit into the free memory is refused with `heap exhausted while reading`.
- **Handlers.** An exhausted stack or heap can't be handled: a handler that would take it is refused ✓.
- **Reports** show 3 calls, or 50 in the file that `--diagnostics` writes, and 200 characters of each value ✓.
- **Debugger (`break`, `invoke-debugger`, `step`).** `break` binds a `continue` restart and calls `invoke-debugger` (honoring `*debugger-hook*` first). When `*debugger-hook*` does not handle the condition, the debugger REPL reads from `*debug-io*` and supports `:continue`/`:c`, `:abort`/`:a`, `:restart N`/`:r N`, `:bt`/`:backtrace`, `:up`, `:down`, `:help`/`:h`, `:quit`/`:q`, and evaluating Lisp forms. On EOF on `*debug-io*`, the debugger exits without hanging (invoking an active `abort` restart if present, or falling back to normal error reporting and exit status 1). `step` instruments evaluated subforms while preserving lexical bindings and multiple values, honors `:step`/`:next`/`:continue`/`:abort` on `*debug-io*`, and runs remaining forms to completion on EOF. `load` binds an `abort` restart and `open` binds a `use-value` restart on `file-error`. Unhandled errors without `*debugger-hook*` still report directly and exit with status 1 in non-interactive runs.
- **Warnings about missing names** can be left out by mistake. A program that asks whether a name is defined, as in `(fboundp 'p::helper)`, gets no warning about a missing `helper` of any other package either ✓:
  names are compared without their packages here. An error when the code runs is still reported ✓. Way round: run the code that uses the name.
- **Text** must be UTF-8. For another file the message is only `cannot read`.

## Time

**A program that doesn't end** can be bounded with `--max-calls N` (exits 4) or scoped with `arterial:with-call-limit` (signals `arterial:call-limit-exceeded`). Without a call limit, nothing stops a non-terminating form, and interrupting it shows no report of where it was; use `timeout`. `equal` of two circular lists is
such a case; the standard allows it. So is a circular list for a function that needs all of it, such as `length`, `find`, `member` or `mapcar`; `every`, `some` and `subseq` with an end signal a `type-error`.

**Collection pauses** grow with the data that is live. arterial stops while it collects:

| Live data | Usual pause | Longest seen |
| --- | --- | --- |
| Lists, 100 MiB | 48 ms | 97 ms |
| Lists, 500 MiB | 258 ms | 572 ms |
| Strings of 10 characters, 100 MiB | 47 ms | 107 ms |
| Strings of 262,144 characters, 100 MiB | 26 ms | 37 ms |
| Hash table with 4 million integers, 128 MiB | 43 ms | 74 ms |

The longest pauses come while the data is still growing. Single pauses over 100 ms begin at about 75 MiB of lists. We mean to shorten them.

**Arterial vs SBCL 2.7.0**, median of 3 runs in milliseconds (`sbcl-2.7.0`, measured 2026-12-30T02:23Z on commit `d53e08c`, binary `/tmp/arterial-c47/arterial`, harness `benchmarks/run_benchmarks.py`):

| Workload | Arterial (ms) | SBCL 2.7.0 (ms) | Ratio |
| --- | --- | --- | --- |
| `fib30` (`(fib 33)`) | 76.51 | 103.20 | 0.74x |
| `tak` (100× `(tak 18 12 6)`) | 51.48 | 58.63 | 0.88x |
| `cons200k` (10× 200k conses) | 47.16 | 53.31 | 0.88x |
| `hash50k` (10× 50k `eql` get/set) | 42.79 | 31.82 | 1.34x |
| `clos-dispatch` (500k calls) | 20.93 | 22.83 | 0.92x |
| `amop-slot-read` (200k `slot-value-using-class`) | 4.30 | 4.61 | 0.93x |

**Threads, STW GC, and loopback TCP/TLS 1.3** (same `sbcl-2.7.0` run, 2026-12-30):
- Thread spawn+join: `78.95ms` total, `p50=0.032ms`, `p95=0.057ms` (RSS `8556KB` -> `15352KB`); 16 live threads: `17052KB` vs `15516KB` pre (`96.0 KB`/thread).
- STW GC pauses (30 collections): `p50=0.980ms`, `p95=1.101ms`, `max=1.102ms`.
- TCP loopback echo: 64 B `p50=77.0us`, `p95=109.0us`, `p99=683.0us`; 2 MiB echo `43.3ms` (`46.2 MiB/s`).
- TLS 1.3 loopback echo: 64 B `p50=129.0us`, `p95=173.0us`, `p99=889.0us`; 2 MiB echo `69.8ms` (`28.7 MiB/s`).

Five of six core workloads beat SBCL 2.7.0 (`fib30` 0.74x, `tak` 0.88x, `cons200k` 0.88x, `clos-dispatch` 0.92x, `amop-slot-read` 0.93x), and all six are well under the 3.0x target. In the expanded `perf-study` suite (`sbcl-2.7.0.json` vs SBCL 2.7.0), all four scalar workloads beat SBCL 2.7.0 (`scalar-double-float` `84.61` vs `161.96ms` = `0.52x`, down from `723.5ms` before c45 unboxed SSE2 loops; `scalar-fixnum-loop` `0.50x`; `scalar-octet-vec` `0.04x`; `scalar-bignum-add-mul` `0.71x`), `gc-young-churn` is `0.46x` (`10.4` vs `79.9 MB` HWM), `gc-mt-stw-pauses-4t/8t` are `0.71/0.87ms` vs `9.17/8.79ms`, `cold-load-cl-ppcre` is `0.09x`, and with `--precompile` `gc-mt-churn-warm-1t/4t/8t` run at `0.62x-0.70x` and cold at `1.04x-1.19x` (raw un-precompiled cold `1.85x-2.17x`).

Pause table above: December 2026, a build with a clock around each collection, median and longest of 3 to 5 runs on the same x86-64 guest. Benchmark table: wall-clock timing inside each workload via `get-internal-real-time`, median of 3 runs (individual runs recorded in `benchmarks/runs/sbcl-2.7.0.json` and `benchmarks/perf-study/sbcl-2.7.0.json`); times vary from run to run.

## Known wrong answers

None is known at this revision. Where the standard leaves a choice, see [KNOWN-DIFFERENCES.md](KNOWN-DIFFERENCES.md).

## Missing

- **Platform:** Linux on x86-64 only.
- **Blood** is pre-alpha itself. arterial needs exactly version 0.0.24; another one may not build it.
- **Language:** As of `pre-release` (2026-12-30), `tests/symbols.sh` reports `995` supported, `16` partial, and `1` refused of `1,012` roles, and the ANSI suite passes `21,943 / 21,953` tests (`10` confirmed non-bug failures, `0` refused/crashed/unrunnable). `spec/symbols.tsv` lists every standard name. (Earlier snapshot on 2026-12-25: 67/200 everyday forms worked, 133 refused, 0 wrong.)

### Everyday forms that are refused

The message names what is missing ✓. If a new version can do more, this table changes with it.

| Area | Refused | What works |
| --- | --- | --- |
| Definitions | nothing that we know of | functions called `(setf name)`, including standard places such as `(setf car)` and mutable structure accessors; `defun` and `defmacro` anywhere, so functions can share a variable of a `let` around them; `flet`, `labels`, `macrolet`; closures; `defvar` and `defparameter` anywhere |
| Other definitions | `find-class` with an environment; `*` as a type by itself; `subtypep` for types so large that it takes too long; a global symbol macro with a standard name; a symbol macro twice in one form; a `:reader` name that a non-generic function has | `defstruct` (including `:print-function` and `:print-object`), `define-condition`, `deftype`, `defsetf`, `define-modify-macro`, `find-class`, `class-of`, `defpackage`; `eval-when` |
| Changing places | nothing that we know of | `(setf (values ...))`, `(setf (subseq ...))` on lists, strings and vectors, `psetf`, `rotatef`, `shiftf`, `remf`, `psetq`, `setf`, `push`, `pushnew`, `pop`, `incf` and `decf` of variables, parts of lists, elements of vectors and strings, slots of structures, `getf`, `get`, `symbol-plist` and `gethash`; `remf` |
| Loops | nothing that we know of | `do`, `do*`, `dotimes`, `dolist`, `prog`, `prog*`, `tagbody`; `loop` with or without clauses (`being`, `and`, `loop-finish`, and its other clauses) |
| Lists | nothing that we know of | `get-properties`, `union`, `intersection`, `set-difference`, `subsetp`, `list*`, `make-list`, `acons`, `pairlis`, `rassoc`, `subst`, `sublis`, `tree-equal`, `ldiff`, `append`, `reverse`, `nreverse`, `nconc`, `last`, `butlast`, `mapcar`, `mapc`, `mapcan`, `maplist`, `member`, `assoc`, `assoc-if`, `getf` |
| Sequences | `(make-sequence '(vector nil) 2)` and other types with elements that are neither characters nor bits nor any objects | `make-sequence`, `merge`, `mismatch`, `map-into`, `nsubstitute`, `length`, `subseq`, `find`, `count`, `reduce`, `every`, `coerce`; `sort`, `position`, `find-if`, `remove-if-not`, `remove-duplicates`, `substitute`, `map` |
| Arrays | shrinking storage below the end of any nonempty displaced view ever created on it, even one no longer in use; an array read inside a backquote; a string with a fill pointer as the destination of `format`, or as the first argument of a function that signals a condition | `adjust-array` preserves the identity of adjustable arrays, including when changing their displacement. Existing views follow their targets. Specialized `(unsigned-byte 8)` arrays (`RAW_OCTETS`). Bit operations on overlapping views use the original bits of both inputs. Arrays of rank 0 through 63, displaced vectors and grids, `#2A(...)`, `array-dimensions`, `row-major-aref`. `*print-length*` and `*print-level*` apply to each dimension. With `*print-readably*`, a grid with specialized elements or a nonzero dimension after a zero signals `print-not-readable`. `make-array` with `:fill-pointer`, then `vector-push-extend`, `vector-push`, `vector-pop`; `make-array`, `vector`, `aref`, `svref`, `elt`, `fill`, `replace`, `make-string`, `#(1 2)`, `#3(1 2)` (the last object fills the remaining positions). A vector can contain a circular object, but a circular list of vector elements signals a `reader-error` ✓; bit vectors, including those with fill pointers: `#*101`, `bit`, `sbit`, `bit-and` and the other ten operations |
| Numbers | nothing that we know of | `1.5`, `1.5d0`, `float`, `coerce` to a float type; `+`, `-`, `*`, `mod`, `rem`, `min`, `max`; `floor`, `truncate`, `round`, `abs`, `expt`, `gcd`, `lcm`, `isqrt`, `logand`, `logbitp`, `ash`; `/`, which gives a ratio if something is left over: `(/ 1 3)`; `1/2`, `numerator`, `denominator`, `rational`, `rationalize`, `signum`; `sqrt`, `exp`, `log`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `sinh`, `cosh`, `tanh`, `asinh`, `acosh`, `atanh`, `cis`, `phase`; `#c(1 2)`, `complex`, `realpart`, `imagpart`, `conjugate`; `random`, `make-random-state`; `ffloor`, `fround`, `decode-float`, `scale-float`, `float-sign` |
| Input and output | standard input that is not UTF-8; closing the terminal | `open`, `with-open-file`, Gray streams (`gray:stream-file-position`, `read`), buffered and bulk binary file I/O; Output to the terminal: `print`, `princ`, `write-line`, `(format t "a")` ✓. `--print-values` also prints each top-level form's value. `format nil`, `with-output-to-string`, `parse-integer`. Input from standard input and from strings: `with-input-from-string`, `make-string-input-stream`, `read`, `read-char`, `unread-char`, `peek-char`, `read-line`, `read-delimited-list` ✓; streams made of others, as `make-broadcast-stream` and `make-concatenated-stream` make them ✓ |
| `format` | a scale factor beyond 100,000 | `~a ~s ~w ~d ~x ~b ~o ~r ~c ~p ~f ~e ~g ~$ ~% ~& ~| ~t ~:t ~_ ~i ~* ~? ~{ ~[ ~( ~< ~<...~:> ~/name/ ~^`; `formatter`, and a function wherever a format control may be ✓ |
| Classes | `:metaclass` other than `standard-class`, `mop:funcallable-standard-class`, or a subclass of them; methods for functions of Lisp such as add-method; redefining metaclasses that already have instances | `defclass` (including live redefinition with `make-instances-obsolete` and `update-instance-for-redefined-class` migrating existing parent and subclass instances), `make-instance`, `change-class`, `with-slots`, `slot-value`, `slot-boundp`, `initialize-instance` and `shared-initialize` with methods of your own; custom metaclasses (subclasses of `standard-class` or `mop:funcallable-standard-class`) with `mop:validate-superclass`, custom `mop:direct-slot-definition-class`/`mop:effective-slot-definition-class`, `mop:compute-slots`, `mop:compute-class-precedence-list`, `mop:compute-default-initargs`, `mop:slot-value-using-class`/`(setf mop:slot-value-using-class)`/`mop:slot-boundp-using-class`/`mop:slot-makunbound-using-class`, `mop:funcallable-standard-class`/`mop:funcallable-standard-object`/`mop:set-funcallable-instance-function`, and `mop:eql-specializer`/`mop:intern-eql-specializer`; `defgeneric`, `defmethod` on these classes, those of Lisp, structures, conditions and with `eql`; custom `:generic-function-class` subclasses of `standard-generic-function` and custom `:method-class` subclasses of `standard-method` in `defgeneric`, `ensure-generic-function`, and `defmethod` (with `mop:generic-function-method-class`); `define-method-combination`; `call-next-method`; `:before`, `:after`, `:around`; `find-method`, `add-method`, `remove-method`; `mop:compute-discriminating-function` and `mop:compute-effective-method` (including auto-reinstall on `defmethod`/`add-method`/`remove-method`/`reinitialize-instance` for overrides on `standard-generic-function`, e.g. `eql` specializers; custom effective methods for standard method combination) |
| Packages | a change of the packages COMMON-LISP and KEYWORD; deleting or renaming these two and COMMON-LISP-USER; a package that uses KEYWORD or itself; a DEFPACKAGE form again with less than before | `make-package`, `use-package`, `export`, `import`, `shadow`, `unintern`, `delete-package`, `do-symbols`, `with-package-iterator` and the rest of the standard's chapter 11 |
| Values of the printer's and reader's variables | a label such as `#1=` inside a backquote | All four `readtable-case` modes for ASCII symbol names, `copy-readtable` and `with-standard-io-syntax`; binding or setting any of them ✓: only what would come out differently is refused; `*print-pretty*`, `*print-readably*`, `*print-escape*`, `*print-base*`, `*print-case*`, `*print-length*`, `*print-level*`, `*print-circle*`, `*read-base*`, `*read-suppress*` and the others |
| Other variables of the standard | nothing that we know of | `*modules*`; Your own special variables; `*standard-input*`, `*standard-output*`, `*error-output*`, `*trace-output*`, `*terminal-io*`, `*query-io*`, `*debug-io*` ✓; `*package*` ✓; `*random-state*` ✓; `*default-pathname-defaults*` ✓ (starts as an empty pathname) |
| Values and functions | `macroexpand` of a macro of the standard, such as `ccase` | `documentation`, `compile` of a lambda expression or a name; `macro-function` ✓, `&environment` in the lambda list of a macro; `symbol-macrolet`, `define-symbol-macro`, `*macroexpand-hook*`; `prog1`, `prog2`, `the`, `eval`, `funcall`, `apply`, `multiple-value-bind`, `complement`, `constantly`, `fboundp`, `fdefinition` |
| Pathnames | home directory expansion; nonlocal hosts and devices; a slash inside logical namestrings | `#P`, physical and registered logical `pathname`, `parse-namestring`, `logical-pathname-translations` (including single-`*` partial wildcard words), physical and logical `make-pathname` host/default handling, logical translation chains for registered hosts, components, namestrings, whole-component `*` and within-component `*`, `?`, and `[...]` character classes, logical `merge-pathnames`, physical and logical `enough-namestring` with a merge-back check, and `pathname-match-p` for physical pathnames and logical pathnames on the same registered host (PATHNAME-MATCH-P arity errors are PROGRAM-ERROR). `enough-namestring` is refused when no string can round-trip through `merge-pathnames`; logical file streams remain unsupported. `merge-pathnames` uses `*default-pathname-defaults*` without filesystem lookup. Undefined logical hosts signal `type-error`; an unregistered logical host for `make-pathname` is rejected, and logical host inheritance for `make-pathname` is supported. |
| Files and tools | nothing that we know of | `load`, `require`, `compile-file`, `trace`, `time`, `sleep`, `get-universal-time` |
| Reader | A nested `#.` or structure constructor that changes readtable case while another object is being read; `#.` before anything but a variable with a value, a literal or a quoted object in a backquote inside another one; `#S(...)` or `#.` around itself | `#'`, `#\a`, `#+`, `#-`, `#x`; UTF-8 symbol and package names; `#.` before any form, and `#S(...)`: the forms and constructors run from left to right once the whole object has been read, so `#.(in-package x)` changes only the package of what is read after it; `#.` after `#+` and `#-`; `SET-DISPATCH-MACRO-CHARACTER` callbacks inside compound forms; comments in `#\|...\|#`, also in each other; backquote, also in another one; `#.` before a variable ✓ |

**Circular array literals**

The reader resolves references back to an array inside its own elements, including `#1=#2A((#1#))`.
When a constructor or read-time evaluation would see the array before its elements are ready, the reader refuses the form.

**Arrays of element type `nil`**

`make-array` accepts element type `nil` for any valid dimensions without initial values (including empty arrays such as
`(make-array '(2 0) :element-type nil)`, one-dimensional arrays such as `(make-array 12 :element-type nil)`, multi-dimensional arrays
such as `(make-array '(2 3) :element-type nil)` and rank-zero arrays such as `(make-array nil :element-type nil)`).
The zero-length result of `make-string`, `make-sequence`, `coerce`, `map`, `merge` and `concatenate` also keeps the requested NIL storage,
and `make-string-output-stream` accepts `:element-type nil` (returning a stream with `stream-element-type` `nil` whose
`get-output-stream-string` returns an empty NIL-element string).
No object belongs to that type: reading an element of a nonempty NIL-element array signals `type-error` expecting `(NOT (ARRAY NIL))`,
writing an element signals `type-error` expecting `NIL`, and writing a character to a NIL-element string output stream signals `type-error`.
Out-of-bounds indices signal `type-error` expecting `(MOD N)`.
Arterial still refuses explicit initial elements, nonempty initial contents, and growth to positive capacity.
A rank-zero array holds one element.

A vector of element type `nil` is a string because `nil` is a subtype of `character` (CLHS STRING, SIMPLE-STRING and NIL).
For `(make-array 0 :element-type nil)` and `(make-array 12 :element-type nil)`, arterial returns true for `stringp` and `simple-string-p`
and false for `simple-base-string`. SBCL 2.2.9 and SBCL 2.7.0 return false for `stringp` and `simple-string-p`.
Ordinary printing shows `""` at length zero (which reads back with element type `character`), `#2A(() ())` for empty multi-dimensional arrays,
and `#<(SIMPLE-ARRAY NIL DIMS)>` at nonzero total size (for example `#<(SIMPLE-ARRAY NIL (12))>`, `#<(SIMPLE-ARRAY NIL (2 3))>`, or `#<(SIMPLE-ARRAY NIL NIL)>`).
With `*print-readably*` true, arterial signals `print-not-readable` to preserve the distinction.

The initial standard I/O streams have type `stream`. Redirecting a standard channel does not turn its Lisp stream into a `file-stream`.

Shared-memory OS threads are supported via the ARTERIAL package with stop-the-world GC safepoints, locks, recursive locks, condition variables, and thread-local dynamic bindings (joined thread stacks, TLS blocks, and descriptors are reclaimed and thread ID slots recycled with generation tags, up to 4,095 concurrent or unjoined threads). Secondary threads can intern both existing and brand-new absent symbols (serialized via `meta_mutex` and synced back into main's package tables on package requests and `join-thread`). `join-thread` preserves all returned multiple values (0..64) and re-signals abnormal worker exits (unhandled conditions or runtime refusals) on the joining thread. Secondary threads cannot yet lazily compile standard functions or mutate package tables; warm required helpers on the main thread before spawning workers. Weak hash tables (key, value, and key-and-value modes) and ordinary hash tables require caller locking for concurrent mutation across threads. Strings and vectors can be changed by `setf` of `aref`, `svref`, `char` and `elt`, and by `fill`, `replace` and `sort` ✓. Lists can be, by `setf`, `rplaca`, `rplacd`, `push` and the like, and by `nreverse`, `nconc`, `mapcan` and `sort` ✓. A structure can't be redefined with other slots ✓.
