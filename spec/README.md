# What arterial must implement

The language definition, written down as data so that programs can use it. Everything here is in our own
words and cites sections of the Common Lisp HyperSpec (CLHS). When this directory and the code disagree,
the code is wrong, unless an entry misstates the standard.

| File | Contents | Checked by |
| --- | --- | --- |
| `symbols.tsv` | Every role of the 978 standard symbols, and arterial's status for it | `tests/symbols.sh` |
| `characters.tsv` | Syntax type and constituent traits of 101 characters | `tests/grammar.sh` |
| `macro-characters.tsv` | The standard macro characters and the characters after `#`, with examples | `tests/grammar.sh` |
| `literals.lisp` | String and character syntax and the names from `characters.tsv` | `tests/grammar.sh` |
| `tokens.lisp` | What a token means: number, symbol, keyword or error | `tests/grammar.sh` |
| `features.lisp` | Tests of features after `#+` and `#-`, and the text that they leave out | `tests/grammar.sh` |
| `lambda-lists.lisp` | The ten kinds of lambda list; two are checked so far, DEFUN's (also LAMBDA's) and DEFMACRO's | `tests/grammar.sh` |
| `calls.lisp` | FUNCALL, APPLY and direct calls of lambda expressions | `tests/grammar.sh` |
| `forms.lisp` | Syntax and scope rules of the 25 special operators and of selected macros and functions | `tests/grammar.sh` |
| `exits.lisp` | Dynamic bindings, transfers of control and cleanup order | `tests/grammar.sh` |
| `variables.lisp` | Lexical and special variables, SPECIAL declarations, PROGV | `tests/grammar.sh` |
| `multiple-values.lisp` | Producing, passing and collecting multiple values | `tests/grammar.sh` |
| `strings.lisp` | String designators, character positions, lengths, reversal and case conversion | `tests/grammar.sh` |
| `packages.lisp` | Package definitions, symbol lookup, identity and printing | `tests/grammar.sh` |
| `eval.lisp` | EVAL, lexical and dynamic scope, function and macro definitions | `tests/grammar.sh` |
| `places.lisp` | Place evaluation order, CASE and ECASE, equality, parity and extrema | `tests/grammar.sh` |
| `classes.tsv` | The classes of figure 4-8: the class of each and its class precedence list | `tests/classes.sh` |
| `values.tsv` | Which values of an inner form each form passes on | `tests/values.sh` |
| `dependencies.tsv` | What a compiled definition depends on, and which changes make it out of date | the tests of slice 3, to come |
| `reports.md` | What an error report looks like | `tests/reports.py`, `tests/messages.py` |

Entries say how firm the standard is. `required`: it fixes the behaviour. `permitted`: it leaves a choice, and
the entry records ours. `undefined`: it says nothing or calls it undefined, so any safe behaviour will do.

## symbols.tsv

Tab-separated; lines starting with `#` are comments. One row for each role of a name: `*` is both a
function and a variable, so it has two rows.

| Column | Meaning |
| --- | --- |
| `name` | The symbol, in upper case |
| `role` | `special-operator`, `macro`, `function`, `accessor` (a function that SETF understands), `generic-function`, `local-macro`, `local-function`, `variable`, `constant`, `type`, `class`, `condition`, `restart`, `declaration`, `lambda-list-keyword` or `symbol` |
| `section` | The CLHS section that defines it |
| `status` | `supported`: behaves as the standard says for every kind of object arterial has. `partial`: some standard uses are refused. `refused`: every use is refused |
| `works` | For `supported` and `partial`: a program, ` => `, and its printed results joined by ` \| ` |
| `lacks` | For `partial`: a program the standard allows and arterial refuses |

A change that supports something new updates the last three columns of its rows, and its review checks them before it merges.

A program may not redefine any of these names as a function or macro, and may not bind the variables that
arterial lacks. It may use other names, such as `LIST`, as lexical variables (CLHS 11.1.2.1.2).

## macro-characters.tsv

`level` is `defined`, `error` (reading it must signal an error) or `undefined`. In `example`, `\n` stands for a
newline. `result` is what arterial prints, or `refused`.

## Grammars

`tokens.lisp` and `literals.lisp` describe characters. The other grammars describe list elements
or combine them with generated characters. `tests/grammar.lisp` uses this notation to generate
examples and judge mutations.

The `program` rows describe shapes for whole programs. The generator fills in names, values and forms,
checks the result against `forms.lisp` and uses `tests/model.lisp` to interpret it.

For each `call`, `literal` or `program` row, changing `refused` to `supported` checks the computed results.
To try just those rows as supported, run `GRAMMAR_AS_SUPPORTED=1 ARTERIAL=/path/to/compiler tests/grammar.sh`.
Set `GRAMMAR_IN_EVAL=1` to wrap each top-level form F of the call and program rows in `(eval 'F)`
with the same expected answers (CLHS 3.8). Literal rows keep their original source text.

A `token` row says `reader-error` where the standard has the reader signal an error. In a program's own text that is `ERROR READER-ERROR`,
or `ERROR END-OF-FILE` if a token, string or list does not end; nothing after it is read (`reports.md`).

| Notation | Matches |
| --- | --- |
| `(seq X ...)` | each X in turn |
| `(? X ...)`, `(* X ...)`, `(+ X ...)` | the sequence at most once, any number of times, at least once |
| `(or X ...)` | any one X |
| `(all X ...)` | the whole input, which every X must match |
| `(list X ...)` | one element that is a list matching the sequence |
| `(refused X)` | standard syntax that arterial refuses. What the grammar rejects is a `program-error` |
| `(at-most-once K X)` | X, if K occurs at most once |
| `dot` | the dot of a dotted list |
| `"."` | that character, unescaped |
| `&key` and similar | that lambda-list keyword |
| any other name | its `define` or `chars` entry, or a terminal explained at the top of the file |
