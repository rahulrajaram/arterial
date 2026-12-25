# Error reports

The standard leaves the debugger's output to the implementation (CLHS 9.1.4.1, INVOKE-DEBUGGER), so all of this is our choice. The value lines
on standard output do not change: a failed form still prints `ERROR TYPE`. The report goes to standard error.

```
FILE:LINE: TYPE: message
  FILE:LINE: (NAME ARG...)
  FILE:LINE: top level
```

- **First line.** LINE is where the list at fault begins; for a variable, where the form around it begins. The message holds the offending value or name,
  printed readably. If a macro made the form, LINE is that of the macro call and the message ends with `in the expansion of NAME`.
- **Frames**, innermost first. Each has the line of the call it is making; the first has the line of the error. Built-in functions have no frame.
  An error in the number of arguments belongs to the caller.
- **Arguments** show what the parameters hold now. Optional parameters that got their default are shown; `&rest` arguments are written out one by one.
  With both `&rest` and `&key`, only the `&rest` elements are shown, as they include the keys. A function without a name shows as `(LAMBDA ARG...)`.
- **Length.** At most 50 frames, then `  N more`. A newline inside a printed object is shown as `\n`, so each frame is one line.
  Each printed value stops after 200 characters, followed by `...`, and printing really stops there, so a circular list cannot run on.
- **While a macro runs**, its frame is followed by `top level` with the line of the macro call. Its error ends the top-level form that contains the call, even if the call
  would never have run or stands inside a `defun`, which then defines nothing. The standard permits this: the compiler may signal errors from macro
  expansion (CLHS 3.2.5), and evaluation may share its strategy (CLHS 3.1). SBCL defines the function, and the error comes when it is called.
- **A redefined function** that is still running keeps its old lines.
- **A refusal** looks the same with the word `refused` in place of the type: `FILE:LINE: refused: message`. No handler sees it. Exit status 3, even after errors.
- **After an error** in a top-level form the program goes on with the next form. The exit status at the end is 1, and 0 only if no form ended in an error.
- **The reader**: `FILE:LINE:COLUMN: reader: message`, columns from 1. At the end of the file the message ends with
  `the form that began on line N is not finished`, N being the outermost one.

Checked by `tests/reports.py`: programs with reports written by hand, and each again with blank lines put in front, which must move every line by that many.
