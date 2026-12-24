# What arterial must implement

The language definition, written down as data so that programs can use it. Everything here is in our own
words and cites sections of the Common Lisp HyperSpec (CLHS). When this directory and the code disagree,
the code is wrong, unless an entry misstates the standard.

| File | Contents | Checked by |
| --- | --- | --- |
| `symbols.tsv` | Every role of the 978 standard symbols, and arterial's status for it | `tests/symbols.sh` |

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

To support something new, change its row in the same commit as the code.

A program may not redefine any of these names as a function or macro, and may not bind the variables that
arterial lacks. It may use other names, such as `LIST`, as lexical variables (CLHS 11.1.2.1.2).
