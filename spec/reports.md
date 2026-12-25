# Error reports

The standard leaves the debugger's output to the implementation (CLHS 9.1.4.1, INVOKE-DEBUGGER), so all of this is our choice. The value lines
on standard output do not change: a failed form still prints `ERROR TYPE`. The report goes to standard error.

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

- **First line.** LINE and COLUMN, both from 1, are where the form at fault begins; for a variable, where the form around it begins. Columns count
  characters. If a macro made the form, it is the macro call. The message holds the offending value or name, printed readably.
- **CODE** names the kind of error, and never changes its meaning: the condition type in small letters, for some followed by `/` and a finer name.
  `arterial --explain CODE` prints what it means and exits with 0, or with 2 if there is no such code. Programs should ignore finer names they don't know.
- **Source line.** The carets mark the form, up to the end of its first line. Of a long line, 120 bytes around the fault are shown. A fault at the end
  of the text has no source line.
- **Frames**, innermost first. Each has the place of the form in its caller that called it. Built-in functions have no frame. The form at top level has none either.
- **Wrong arguments** belong to the caller. The message has the number needed and the number given; the label names the parameters that are
  missing; if there are too many and the call is written as `(NAME ARG...)`, the place is the first argument that does not fit. A note shows the lambda list, and
  where the definition begins. A keyword that the function does not take is marked where it stands, with a similar name of a parameter if there is just one.
- **A value of the wrong type.** The message is `argument N of NAME must be A TYPE, got VALUE`, and the place is that argument if the call is written as `(NAME ARG...)`. The label
  shows what a call or a variable there gave. An argument given by keyword is named by it.
  If the value isn't surely the argument as it was given, but may be a part of it, the message is `NAME needed A TYPE, got VALUE`; if a macro made the form, `expected A TYPE, got VALUE`.
  The code is `type-error/nil` if the value is NIL. If exactly one other argument has the type, a help line asks whether the order is wrong.
- **Accessors of structures** are like built-in functions: the call is at fault, not the DEFSTRUCT.
- **Standard functions** check the number of their arguments when the call runs, like others, after the arguments are evaluated.
- **Arguments** show what the parameters hold now. Optional parameters that got their default are shown; `&rest` arguments are written out one by one.
  With both `&rest` and `&key`, only the `&rest` elements are shown, as they include the keys. A function without a name shows as `(LAMBDA ARG...)`.
- **The same call many times in a row**, from the same place with the same values, is one line with their number. At most 1000 calls are looked at for that.
- **Length.** The text has at most 3 frames, the file of diagnostics 50, then how many more. A newline inside a printed object is shown as `\n`, so each frame is one line.
  Each printed value stops after 200 characters, followed by `...`, and printing really stops there, so a circular list cannot run on.
- **While a macro runs**, its frame is the last, called at the macro call. Its error ends the top-level form that contains the call, even if the call
  would never have run or stands inside a `defun`, which then defines nothing. The standard permits this: the compiler may signal errors from macro
  expansion (CLHS 3.2.5), and evaluation may share its strategy (CLHS 3.1). SBCL defines the function, and the error comes when it is called.
- **A redefined function** that is still running keeps its old places.
- **A refusal** has the word `refused` in place of `error[CODE]`. No handler sees it. Exit status 3, even after errors.
- **After an error** in a top-level form the program goes on with the next form. The exit status at the end is 1, and 0 only if no form ended in an error.
- **The reader** stops the program with `refused[reader]` at the character where it stopped. At the end of the file the message ends with
  `the form that began on line N is not finished`, N being the outermost one.

## The file of diagnostics

`arterial --diagnostics OUT FILE` also writes OUT: one JSON object a line, each written whole as soon as it is known. The first is
`{"event":"run","file":FILE,"hash":H}`, H being the 64-bit FNV-1a hash of the text in hexadecimal, so that a reader can tell whether FILE has changed since.
The others have `"event":"diagnostic"` and:

| Key | Value |
|---|---|
| `severity` | `error` or `refused` |
| `code`, `condition` | CODE and the condition type. A refusal has no condition, and an empty code unless it is the reader's |
| `file`, `start`, `end` | `[LINE,COLUMN]`; `end` is after the last character. Without a known place there is no `start` or `end` |
| `form` | where the form at fault begins, if `start` is a part of it |
| `operator`, `argument`, `expected`, `got` | for a TYPE-ERROR, as far as they are known: the function, the number of the argument from 1, the type that was needed as a type specifier, and the value |
| `message`, `label`, `help` | as in the text; `label` and `help` only if there is one |
| `expansion` | the macros that made the form |
| `frames`, `more` | up to 50 of `{"call":TEXT,"at":[LINE,COLUMN],"times":M}`, with `times` if it is more than 1, and how many are left out |
| `notes` | the other notes |

Keys may be added. A program that reads the file should ignore keys and events that it doesn't know.

Checked by `tests/reports.py`: programs with reports written by hand, and each again with blank lines put in front, which must move every line by that many.
It takes the reports from the file of diagnostics and requires the text to say the same.
