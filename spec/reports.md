# Error reports

The standard leaves the debugger's output to the implementation (CLHS 9.1.4.1, INVOKE-DEBUGGER), so all of this is our choice. With
`--print-values` a failed form still prints `ERROR TYPE` on standard output. The report goes to standard error, on a line of its own.

```
FILE:LINE:COLUMN: error[CODE]: message
  LINE | the source line
       |     ^^^^ label
  help: what may be meant
  note: found in the expansion of MACRO
  note: something else that matters
  in (NAME ARG...), called at LINE:COLUMN, M times in a row
  N more
```

- **First line.** LINE and COLUMN, both from 1, are where the form at fault begins. Columns count
  characters. If a macro made the form, it is the macro call. The message holds the offending value or name, printed readably.
- **CODE** names the kind of error, and never changes its meaning: the condition type in small letters, for some followed by `/` and a finer name.
  `arterial --explain CODE` prints what it means and exits with 0, or with 2 if there is no such code. Programs should ignore finer names they don't know.
- **Source line.** The carets mark the form, up to the end of its first line. Of a long line, 120 bytes around the fault are shown. A fault at the end
  of the text has no source line.
- **Frames**, innermost first. Each has the place of the form in its caller that called it. Built-in functions have no frame. The form at top level has none either.
  A form that EVAL runs has the frame `(EVAL FORM)`. The place of what goes wrong in it is that of the call of EVAL.
  Two things are marked where they are written: a variable without a value, if the name can only be from the call of EVAL (see below), and what a macro passes on to EVAL from the top-level form that is running.
- **Wrong arguments** belong to the caller. The message has the number needed and the number given; the label names the parameters that are
  missing; if there are too many and the call is written as `(NAME ARG...)`, the place is the first argument that does not fit. A note shows the lambda list, and
  where the definition begins. A keyword that the function does not take is marked where it stands, with a similar name of a parameter if there is just one.
- **A value of the wrong type.** The message is `argument N of NAME must be A TYPE, got VALUE`, and the place is that argument if the call is written as `(NAME ARG...)`. The label
  shows what a call or a variable there gave. An argument given by keyword is named by it.
  If the value isn't surely the argument as it was given, but may be a part of it, the message is `NAME needed A TYPE, got VALUE`; if a macro made the form, `expected A TYPE, got VALUE`.
  The code is `type-error/nil` if the value is NIL. A help line asks whether the first two arguments are in the wrong order only if each fits in the other's place.
  When a function that was given to another, such as MAPCAR, meets the value, the message names that function.
- **A name without a meaning** is marked where it stands, also if the form has it twice; if a macro has moved it to a list of its own, only if the form has it just once
  and it can only be from there. It can if just standard macros had a hand in the code. After a macro of the program or EVAL, whose code can have names of its own, the name must be new in this top-level form, be there just once, nothing may have been read since, and the program must not have made it from a string, as with INTERN, FIND-SYMBOL or READ-FROM-STRING. Otherwise the form is marked. A help line
  offers the one name that is at most 2 letters away (1 if it has fewer than 5, none if fewer than 3) and nearer than every other: of the variables or local functions that are
  bound there and whose names the program wrote, also where a macro binds them, and if a macro has put the name into several places, around all of them, then of the functions that the package of the code can use. It also says if a variable is used as a function, a function or macro as a variable, a macro as a function, if a macro was defined
  only after the call was compiled, or if another package has the function, or a macro that the call could mean. Nothing is offered from outside of what EVAL runs. Without a sure advice there is none.
  A name is written as the code there must write it, with its package and `|` where needed. Of the names in one top-level form that nothing defines, only the first 10 get advice.
  Functions are those of the package in which the form was read. After 20 million comparisons in one run (each close one counts 50) no function is offered any more.
- **Accessors of structures** are like built-in functions: the call is at fault, not the DEFSTRUCT.
- **Standard functions** check the number of their arguments when the call runs, like others, after the arguments are evaluated.
- **Arguments** show what the parameters hold now. Optional parameters that got their default are shown; `&rest` arguments are written out one by one.
  With both `&rest` and `&key`, only the `&rest` elements are shown, as they include the keys. A function without a name shows as `(LAMBDA ARG...)`.
- **The same call many times in a row**, from the same place with the same values, is one line with their number. At most 1000 calls are looked at for that.
- **Length.** The text has at most 3 frames, the file of diagnostics 50, then how many more. A newline inside a printed object is shown as `\n`, so each frame is one line.
  Each printed value stops after 200 characters, followed by `...`, and printing really stops there, so a circular list cannot run on.
- **While a macro runs**, its frame is the last, called at the macro call. If the call is the whole form that is evaluated, its error ends that. If it is part of a form, the call
  signals the same error when the program comes to it (CLHS 3.2.5), and that report has the place of the call.
- **A malformed form**, one that no Lisp allows, is a `program-error` at the innermost form that is wrong, when the program comes to it. What stands around it works.
  If a standard macro made the wrong form and arterial cannot be sure that the program is at fault, it is a refusal, before any of the form around it has run.
- **A form found wrong before it runs**, malformed or a call of a macro that signalled an error, is told of at once by one line, as the program may never come to it:
  `FILE:LINE:COLUMN: warning[CODE]: message`, once for each place. CODE and message are those of the error, and the place is the one at fault, in a macro function too. It doesn't
  change the exit status. It is left out if the wrong form is the whole one that is evaluated, or a definition itself, since that is an error at once.
  The report marks the part of the form that is wrong if the text shows it. Codes: `program-error`, `/not-a-function` for a call that begins with
  something else, `/no-block` for `return` and `return-from`, and `/standard-name` for a definition of a function, macro, structure or condition type with a name of Lisp
  itself. The standard leaves that undefined (CLHS 11.1.2.1.2); arterial calls it an error. It allows a *local* function with a name that Lisp gives no function;
  that is a refusal.
- **An error in a cleanup**, after an error that ends the form, has a report of its own. The first error comes first, and the value line names it.
- **A condition that the program signals** has the code `condition` (`control-error` or `program-error` if it is of exactly that type), and its message is `NAME: REPORT`. An error while that report is made is reported
  in its place, with the note `while reporting NAME`. Handlers and the value line still see NAME, and the exit status is 1.
  If a report fails inside another, there is a note for each, the innermost first, and the value line has the outermost.
- **ERROR with a string.** The message is the text that FORMAT makes of it. An object printed by `~A` or `~S` is cut after 200 characters; a string given to them directly, and an integer
  printed by `~D`, `~B`, `~O`, `~X` or `~R`, are not. If FORMAT can't make the text, or it has 10,000 characters or more, the message is the string and the list of the arguments.
- **A redefined function** that is still running keeps its old places.
- **A refusal** has the word `refused` in place of `error[CODE]`. No handler sees it; a note says so if the program has any there. Exit status 3, even after errors.
- **After an error** in a top-level form the program goes on with the next form. The exit status at the end is 1, and 0 only if no form ended in an error.
- **Other warnings** come at the end of the run, on standard error: `warning[undefined-function]` and `warning[unbound-variable]` for each name that a form uses, that nothing has defined, given a value or declared special by then
  and that no error has named, at its first use. They don't change the exit status. Left out are functions that the text gives, quoted, to FBOUNDP, SYMBOL-FUNCTION or FDEFINITION, variables that it gives to BOUNDP, SET, PROGV or a SPECIAL declaration, and
  everything if the program was refused or could not be read to its end, as the rest of it may define the names.
- **`warning[slot-type]`** follows them for each constant that cannot go into a slot of a structure because of its `:type`: a constant that `setf` stores, that a constructor is given, or that is the slot's own form where a constructor
  is given nothing; a note says which. Left out are places where that error has been reported, types with `satisfies`, `cons` or a type that was not defined yet, keyword arguments after a key that is not written as a keyword, and
  slots whose variable a form in the constructor's lambda list may assign. They don't change the exit status either.
- **A value of the wrong type for a slot**, given to a constructor, is marked at the call of the constructor, as the mistake is there; the note `the slot is declared at LINE:COLUMN` names the DEFSTRUCT.
- **A definition that ended in an error** has a note: `so NAME is not defined`, or `the older definition of NAME still stands`;
  for a variable, `so NAME has no value`, or `the older value of NAME still stands`. After a PROGN, LOCALLY or EVAL-WHEN at top level, nothing is said of names that mean something, as it may have defined them. Nothing is said either of a definition inside another form, such as LET or WHEN, which might not have run. If the only error of a later form is that exactly that name is not
  defined, it gets no report of its own, but all such forms get one line: `FILE: N later forms failed only because NAME is not defined (see LINE:COLUMN): lines ...`.
  With `--print-values` the output still has the value line of each, and the file of diagnostics a record of each, with `caused_by`. Once the program has used MAKUNBOUND or PROGV, which can take a value away again, this is no longer said of variables, only of functions.
- **A mistake in the text**, which no Lisp could read, is an error, and nothing after it is read. The forms before it have run. The value line is `ERROR READER-ERROR`, or `ERROR END-OF-FILE`
  if the text ends inside a form; the exit status is 1. The report marks the character or name at fault, or where the innermost list, string or name began that is not finished.
  A note says what was not run. Another one names the first line whose indentation does not fit the parentheses before it, if there is one. Warnings about names are left out, as the rest may define them. Codes: `reader-error`, `end-of-file`, and
  `reader-error/unmatched` for a closing parenthesis too many, `/comma` for a comma outside a template, `/no-package` and `/not-exported` for a name with a package prefix.
- **A notation that arterial lacks** is a refusal, `refused[reader]`, at the character where the reader stopped. So is `#\NAME` with a name arterial doesn't know: which names there are is up to each Lisp (CLHS 13.1.7). If it can't tell which of the two it is, it is a refusal.

## The file of diagnostics

`arterial --diagnostics OUT FILE` also writes OUT: one JSON object a line, each written whole as soon as it is known. The first is
`{"event":"run","file":FILE,"hash":H}`, H being the 64-bit FNV-1a hash of the text in hexadecimal, so that a reader can tell whether FILE has changed since.
The others have `"event":"diagnostic"` and:

| Key | Value |
|---|---|
| `severity` | `error`, `refused` or `warning` |
| `id` | the number of a warning |
| `code`, `condition` | CODE and the condition type. A refusal has no condition, and an empty code, or `reader`. `output` is the code if standard output takes no more, which also ends the run |
| `file`, `start`, `end` | `[LINE,COLUMN]`; `end` is after the last character. Without a known place there is no `start` or `end` |
| `form` | where the form at fault begins, if `start` is a part of it |
| `operator`, `argument`, `expected`, `got` | for a TYPE-ERROR, as far as they are known: the function, the number of the argument from 1, the type that was needed as a type specifier, and the value |
| `message`, `label`, `help` | as in the text; `label` and `help` only if there is one |
| `expansion` | the macros that made the form |
| `frames`, `more` | up to 50 of `{"call":TEXT,"at":[LINE,COLUMN],"times":M}`, with `times` if it is more than 1, and how many are left out |
| `notes` | the other notes |
| `caused_by` | the place of the error that left the name undefined; only if this error has no report of its own in the text |
| `tag` | active dynamic diagnostic tag string from `arterial:with-diagnostic-tag`; omitted when unset |
| `restarts` | with `--diagnostics-restarts`, array of mechanically observed active restarts for unhandled errors (each with `name`, optional `args` or `required`/`rest`/`keys`, optional literal `report`, and optional `start`/`end`); omitted for exit-3 refusals and when the flag is off |

The warning of a form found wrong before it runs is written after the top-level form that contains it, and never withdrawn. Other warnings are written before each form that can do more than define something, so they are there even if it never ends. A later form may settle one:
then `{"event":"withdrawn","id":N,"reason":R}` follows, R being `defined`, also if a later form gives the name to FBOUNDP or another of those above, `happened` if an error has named it, also as a definition that failed, or `unread` if the run ends before the rest of the program is read, which may define it. Those left at the end are the ones in the text.

Keys may be added. A program that reads the file should ignore keys and events that it doesn't know.

Checked by `tests/reports.py`: programs with reports written by hand, and each again with blank lines put in front, which must move every line by that many.
It takes the reports from the file of diagnostics and requires the text to say the same.
`tests/messages.py` calls the library's functions with many values and tries what the reports say: that a value of the type asked for is taken and no other,
and that the advice on the order, on `#'NAME` and on similar names works.
