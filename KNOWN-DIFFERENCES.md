# Known differences

Where the standard leaves a choice and arterial chooses otherwise than SBCL.

- **Type declarations are not checked.** SBCL treats `(declare (type fixnum x))` as an assertion and signals an
  error when a value of another type is bound to `x`. arterial accepts the declaration and ignores it. Operations
  still check their arguments, so a wrong type is reported where it matters, not where it was declared.
- **The `:type` of a structure's slot is checked, and stays what it was at the `defstruct`.** What a constructor or `setf` puts into the slot has that type,
  or there is a `type-error` and the slot keeps its value; a constant that cannot fit is also a warning. The standard leaves the check to the implementation. If a name of `deftype` in it is defined again,
  the slot keeps the old type, except inside `(cons ...)` or if the name was not defined yet at the `defstruct`: then each use looks it up; in SBCL a `setf` that is compiled later takes the new one. The error names the type as the program wrote it.
- **A slot that a constructor leaves unset with `&aux` is `nil`, whatever its type.** The standard leaves reading it undefined; SBCL signals a `type-error`.
- **A declaration that can mean nothing is refused.** That is one with a list that is no type, an `optimize` quality
  other than the five standard ones, or a standard name as a special variable. The standard leaves these undefined.
- **`defconstant` with another value is an error without a way to continue.** The report names both values. SBCL
  signals an error that offers to keep the old value or take the new one.
- **An exit to something that is already being left is a `control-error`.** In
  `(block a (block b (unwind-protect (return-from a 1) (return-from b 2))))` the second exit has no target any more.
  The standard leaves this undefined; SBCL lets the second exit win. A `handler-case` between the two is passed over in the same way: an error that the cleanup
  signals is a `control-error` for the handlers outside of `a`.
- **An error that nothing handles still ends its top-level form if a cleanup fails or tries to leave the form.** Every
  error is reported, and the form's result is the first. SBCL enters its debugger.
- **`~` at the end of a line in a format control skips the whitespace that follows only up to the next newline.** So
  says CLHS 22.3.9.3; SBCL also skips empty lines.
- **A reader of a condition slot signals a `type-error` for any other object.** In SBCL it is a generic function, and the
  error is that it has no applicable method.
- **An exhausted stack or heap is a `storage-condition` and no `error`,** as in CLHS. A handler that would take one is refused.
  In SBCL an exhausted heap is also an `error`.
- **`~:(` and `~@(` take as part of a word what Unicode calls alphabetic or a number.** So `²`, a Roman numeral and a
  combining vowel sign do not end a word. In SBCL they do.
- **`prin1` of a character outside ASCII writes the character itself,** as in `#\é`. SBCL writes its Unicode name.
  The control characters 128 to 159 are written by number, as `#\U+0085`.
- **A function whose lambda list or declarations are wrong signals that on every call,** when `compile` made it. The second and third value of `compile` are true then, as in SBCL,
  and also if a form inside is malformed. A call with the wrong number of arguments, or a constant of the wrong type, is not found before it runs. The standard leaves this open.
- **`eval` compiles each part of a form just before it runs it.** What the compiler can't do ends the program where the
  form is evaluated, and no handler sees it. SBCL evaluates simple calls without its compiler.
- **A malformed form is an error when the program comes to it,** as in SBCL, and the forms around it work: `(list (if nil (if) 2))` is `(2)`. A line on standard error tells of
  it when it is compiled. The innermost wrong form is replaced; one with a wrong list of variables or parameters is so as a whole. If that is the whole form that `eval` or
  the file gives, or a definition itself, as in `(defun f (x x) 1)`, evaluating it is the error, and nothing is defined. In a clause of `handler-case` or `restart-case` a
  wrong form counts only if the clause is chosen, as in SBCL. So does a name that no variable can have, `(error (5) 1)`, where SBCL signals an error for the whole `handler-case`.
- **A `setq` with a wrong pair sets nothing:** `(setq x 5 5 6)` leaves `x` as it was. SBCL sets `x` first. The standard leaves open what has happened before such an error.
- **An error that a macro function signals inside a form is signalled again, as it was, where the call stands.** No handler from outside the macro function sees it earlier. SBCL makes
  it a `program-error`. One that it only passes to `signal`, and then goes on, is seen by no handler outside; in SBCL it is. If the call is the whole form that is evaluated, its error is one of evaluating it, and handlers see it while the macro function runs.
- **A definition whose evaluation is left by a macro function,** with `throw` for example, leaves nothing behind: no type, function, reader or special variable, and what had the name before stays.
  What a macro called in it defines for itself stays. A condition type that it defines below the one that was left keeps that type as its parent:
  once the outer one is defined, a handler for it doesn't get conditions of the other, and defining the other again is refused.
- **`go` without its tag and `return-from` without its block are malformed too.** The standard leaves both undefined.
- **`*macroexpand-hook*` gets the calls of the program's own macros and symbol macros, not those of Lisp's macros.** `when`, `setf`, `dolist` and the others are part of the compiler or
  written for it, and are expanded without a hook. What `macroexpand` is asked about goes through the hook too.
- **A list may stand after `&whole` in a macro's lambda list,** as wherever a parameter's name can stand (CLHS 3.4.4.1): with `(&whole (name a) b)` the call `(m 7)` gives `name` the value `m`.
  SBCL signals an error for that call.
- **Making a symbol macro special is a `program-error`,** by `defvar`, `defconstant` or `proclaim`. In SBCL it is an error of another type. The standard asks for a `program-error` the other way round.
- **Macro calls are expanded also in code that can never run.** The standard leaves open when, and how often, a macro
  function is called. SBCL can leave such a call out, and expands in another order.
- **`(setf (symbol-function 'name) ...)` turns a macro into a function,** as the notes of CLHS SYMBOL-FUNCTION allow. In SBCL the name stays a macro.
- **A comma outside a backquote is no error in a text that `#+` or `#-` leaves out,** and neither is a character after `#` that no Lisp defines. The
  text may be meant for another Lisp.
- **What `floor`, `mod` and the others leave over of floats is exact.** It is what remains of the two floats themselves, rounded only if no float is that number:
  `(rem 1d300 7d0)` is `1.0d0`. The quotient is exact too. SBCL divides, rounds and multiplies back, and so gets other digits, or an overflow where there is none.
- **A float too small for its format becomes the nearest one below the smallest normal float, or zero.** No `floating-point-underflow` is signalled, whatever `safety` says.
  In a program's text such a number is a `reader-error` only if it would become zero.
- **Too large a result is a `floating-point-overflow`, and a zero divisor a `division-by-zero`, also for floats.** There is no infinity and no value that is not a number.
- **Floats are printed with the fewest digits that read back as the same float, also the smallest ones:** `5.0d-324`, where SBCL writes `4.9406564584124654d-324`.
  If two such numbers are equally near, the one with the even last digit is written: `433429.12`, in SBCL `433429.13`.
- **`max` and `min` return the argument itself, never converted, and the first of those that are equal:** `(max 1 1.0)` is `1`. The standard leaves both open.
