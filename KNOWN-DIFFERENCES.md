# Known differences

Where the standard leaves a choice and arterial chooses otherwise than SBCL.

- **Type declarations are not checked.** SBCL treats `(declare (type fixnum x))` as an assertion and signals an
  error when a value of another type is bound to `x`. arterial accepts the declaration and ignores it. Operations
  still check their arguments, so a wrong type is reported where it matters, not where it was declared.
- **`the` always checks the values that its type names.** One of another type is a `type-error` with that value, also when `the` is a place, before anything is
  stored. A value that is missing counts as `nil`, except after `&optional`. The standard leaves a wrong value undefined; SBCL signals the same error, but lets some
  go when it doesn't know how many values there are: with `(defun two () (values 'a 1))`, `(multiple-value-list (the character (two)))` is `(a 1)` there. A type that `typep` doesn't know here is refused, except that one like `(function (t) t)` asks only for a function.
- **The `:type` of a structure's slot is checked, and stays what it was at the `defstruct`.** What a constructor or `setf` puts into the slot has that type,
  or there is a `type-error` and the slot keeps its value; a constant that cannot fit is also a warning. The standard leaves the check to the implementation. If a name of `deftype` in it is defined again,
  the slot keeps the old type, except inside `(cons ...)` or if the name was not defined yet at the `defstruct`: then each use looks it up; in SBCL a `setf` that is compiled later takes the new one. The error names the type as the program wrote it. If a structure narrows the type of a slot that it includes, `setf` with the accessor of the included structure checks only the wider type, so the slot can get a value that its own type excludes.
- **A slot that a constructor leaves unset with `&aux` is `nil`, whatever its type.** The standard leaves reading it undefined; SBCL signals a `type-error`.
- **A nested array at the print-level limit prints as `#`.** For example, `(write-to-string #2A((#2A((1)))) :level 2)`
  gives `"#2A((#))"` (CLHS `*print-level*`). SBCL keeps the inner array prefix and prints `"#2A((#2A#))"`.
  The initial array keeps its prefix. Its implicit lists are truncated by dimension (CLHS 22.1.3.8), so
  `(write-to-string #2A((1)) :level 0)` gives `"#2A#"`. A rank-zero array adds no list level.
- **`make-array` takes an `:initial-element` that is not of the `:element-type`,** as in `(make-array 3 :element-type 'fixnum :initial-element nil)`. The page says that it
  must be of that type and names no error. SBCL signals a `type-error`.
- **A declaration that can mean nothing is refused.** That is one with a list that is no type, an `optimize` quality
  other than the five standard ones, or a standard name as a special variable. The standard leaves these undefined.
- **`(float-sign 2d0 3.0)` is `3.0`, a single float.** The standard asks for the absolute value of the second argument. SBCL gives a double.
- **`(decode-float -0.0)` gives the sign `-1.0`, and `(integer-decode-float -0.0)` gives `-1`.** One sentence of the standard asks for `1.0` if
  the float is greater than or equal to zero, as a negative zero is. But the significand of a negative zero counts as a positive zero, so the
  sign would be lost, and `(float-sign -0.0)` is `-1.0`. SBCL gives `-1.0` and `-1` too.
- **`integer-decode-float` gives zero the smallest exponent of its format.** The standard allows any integer. SBCL gives 0.
- **`(/ 0 -0.0)` is a `division-by-zero`,** as with any other zero for the divisor. SBCL signals `floating-point-invalid-operation`.
- **`sqrt`, `exp`, `log`, `sin` and the other irrational functions give the nearest float,** each part of a complex result too, for arguments of any size. SBCL's last digit is often
  another one, and with a large integer or ratio more than that. The result is a float also where it could be an integer: `(sqrt 4)` is `2.0`. They take about a tenth of a millisecond.
- **`(atanh -2)` has the imaginary part `-1.5707964`.** The page puts the cut to the left of -1 in quadrant III, but its formula gives the opposite sign for this cut and for the other one.
  SBCL has the plus sign on both.
- **`(phase -0.0)` is `0.0`,** as the page defines the phase of zero to be zero. In SBCL it is pi.
- **`(expt 0 0.0)` is a `division-by-zero`.** The standard leaves zero to the power of a zero that is no integer undefined. SBCL signals an error of its own.
- **Products and quotients of complex floats are rounded once,** so each part is the float nearest to the exact result: `(expt #c(1.0 2.0) 2)` is
  `#C(-3.0 4.0)`. SBCL rounds after each step and can lose digits: it gives `#C(-3.0000005 3.9999998)`. The standard leaves the precision open.
- **`(complex integer)` is the same type as `(complex rational)`,** so `(typep #c(1/2 2) '(complex integer))` is true. The standard has the type
  hold what can be kept with integer parts, and arterial keeps all rational parts alike. SBCL looks at the parts.
- **`(/ 1 #c(0.0 0.0))` is a `division-by-zero`.** SBCL signals `floating-point-invalid-operation`.
- **`continue` after a symbol that `defpackage` was to import and that is missing makes it in the new package.** SBCL makes it in the other one.
  The standard says that no symbol is made in any package but the one being defined.
- **`defconstant` with another value is an error without a way to continue.** The report names both values. SBCL
  signals an error that offers to keep the old value or take the new one.
- **An exit to something that is already being left is a `control-error`.** In
  `(block a (block b (unwind-protect (return-from a 1) (return-from b 2))))` the second exit has no target any more.
  The standard leaves this undefined; SBCL lets the second exit win. A `handler-case` between the two is passed over in the same way: an error that the cleanup
  signals is a `control-error` for the handlers outside of `a`.
- **An error that nothing handles still ends its top-level form if a cleanup fails or tries to leave the form.** Every
  error is reported, and the form's result is the first. SBCL enters its debugger.
- **An error that nobody handles ends its form, also if its report fails or leaves.** If the report function exits with
  `throw`, `return-from` or a restart, the message says "its report failed". SBCL lets that exit happen, and the program goes on.
- **A mistake in a format control is an error when `format` gets there,** so what stands before it is written, and a mistake that is never reached does not matter. That holds for a
  `~:^` outside `~:{` and `~:@{` too, and for `formatter`. SBCL reads the whole string first.
- **`~:^` in the string of a `~@?` can end the `~:{` around it,** as the page of `~@?` says that the string counts as if it stood there. SBCL signals an error.
- **What `~{` takes must be a list, and a parameter must be a number where one is needed,** also if nothing is done with it, as in `(format nil "~0{~a~}" 5)`. SBCL goes on.
- **`~f`, `~e`, `~g` and `~$` round the exact value of the number once, and from the middle between two away from zero.** So `(format nil "~,2e" 637.5)` is `6.38e+2`, and 9.96 with one digit is
  `1.0e+1`. SBCL sometimes rounds twice or takes the last digit away, and it writes `6.37e+2` and `10.0e+0`. A ratio is not made a float first if the number of digits is given. An integer never is.
- **`~g` without a number of digits takes as many as its page says,** so `(format nil "~g" 1e10)` is `1.0000000e+10`. SBCL writes `10000000000.` with four spaces.
- **The exponent of zero is zero in `~e`,** whatever the scale factor. If a scale factor does not fit the number of digits, there are as many
  more digits as it needs, as the page says: `(format nil "~,2,,4e" 1234567.0)` is `1235.e+3`. SBCL writes `1230.0e+3`.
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
- **A symbol of decimal digits has bars under any `*print-base*`,** so `|19|` has them in base 2. SBCL writes `19` there.
- **`*print-level*` counts a structure without slots as an object with components,** so at the limit it is `#`. SBCL writes it in full.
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
- **While `*read-suppress*` is true a comma outside a backquote is read over together with the form after it.** SBCL reads over the comma only.
- **`rotatef` and `shiftf` evaluate the subforms of all places before they read the first place,** as SBCL does. The notes of CLHS SHIFTF
  can be read so that each place is read right after its own subforms. It matters only if a subform changes an earlier place.
- **`(setf (symbol-function 'name) ...)` turns a macro into a function,** as the notes of CLHS SYMBOL-FUNCTION allow. In SBCL the name stays a macro.
- **A comma outside a backquote is no error in a text that `#+` or `#-` leaves out,** and neither is a character after `#` that no Lisp defines. The
  text may be meant for another Lisp.
- **What `floor`, `mod` and the others leave over of floats is exact.** It is what remains of the two floats themselves, rounded only if no float is that number:
  `(rem 1d300 7d0)` is `1.0d0`. The quotient is exact too. SBCL divides, rounds and multiplies back, and so gets other digits, or an overflow where there is none.
- **Tiny floats round to a representable float or zero.** With a local `(declare (optimize (safety 3)))`, supported real calls to `exp` and
  floating-point `expt` signal `floating-point-underflow` when a nonzero result rounds to zero. At lower safety levels and by default they return the rounded zero.
  The built-in `funcall` and `apply` forward the call site's safety level. A user-defined wrapper uses the safety level of its own call.
  For a nonzero complex base and a positive integer power, `expt` also checks whether the entire result became zero.
  This check does not cover a single component rounding to zero or the intermediate products used for negative powers.
  In a program's text such a tiny number is a `reader-error` only if it would become zero.
- **Too large a result is a `floating-point-overflow`, and a zero divisor a `division-by-zero`, also for floats.** There is no infinity and no value that is not a number.
- **Floats are printed with the fewest digits that read back as the same float, also the smallest ones:** `5.0d-324`, where SBCL writes `4.9406564584124654d-324`.
  If two such numbers are equally near, the one with the even last digit is written: `433429.12`, in SBCL `433429.13`.
- **`max` and `min` return the argument itself, never converted, and the first of those that are equal:** `(max 1 1.0)` is `1`. The standard leaves both open.
- **`equalp` of two random states is true only for one and the same,** also when both would give the same numbers next. The standard compares structures by their slots, but
  doesn't say whether a random state is one. In SBCL such a copy is `equalp`.
- **Every character is a `base-char`, and there is no `extended-char`.** CLHS 13.1.4 leaves both to the implementation. So `(subtypep 'character 'base-char)` is true, and each string is a `base-string`.
  In SBCL only ASCII characters are base characters.
- **`subtypep` says that two structure or condition types have no object in common until a type is defined below both.** Then the answer changes, as the page of `subtypep` allows for types
  defined at run time. SBCL answers `nil nil` for conditions.
- **`subtypep` tells types of floats apart exactly.** Nothing lies between neighbours, so `(single-float (1.0) (1.0000001))` is the empty type. SBCL doesn't notice.
- **`call-next-method` with other arguments is an error if other methods would apply to them, or the same ones in another order.** Its page says that this should be signaled; SBCL goes on.
- **Keywords are checked in each call of a generic function if it or any of its methods has `&key`,** as CLHS 7.6.5 says. SBCL looks only at the generic function's own lambda list, and lets an unknown
  keyword pass where a `:before` or `:after` method applies. A method with `&rest` and no `&key` adds no keyword to those that are accepted, also if it is the only one that applies. If another
  method of the function has `&key`, such a call is an error unless it passes `:allow-other-keys t`; SBCL lets it pass.
- **`defgeneric` for a name with an ordinary function or a macro is a `program-error`, `defmethod` for it another `error`,** as their pages say.
- **A class does not stand for a condition in `error`, `signal`, `warn` and `cerror`.** It is a `type-error`, because the standard lets a symbol, a string, a function or a condition do so. SBCL makes a condition of the class. As a type a class is taken everywhere.
- **`coerce` to a type such as `(cons integer)` checks the elements of what it made.** SBCL gives a list that is not of the type.
- **The initform of a shared slot runs when `defclass` does,** or, if it is inherited, as soon as all superclasses are defined. SBCL waits in some cases until the class is used.
- **A `defclass` form that is an error leaves no class,** and the old one as it was if there is one. In SBCL a class can stay whose superclasses have no order.
- **`make-instance` looks at the value of `:allow-other-keys` in each call.** SBCL remembers an earlier answer for the same keywords, though the value was `nil` then.
- **The `:type` of a slot of a class is not checked,** which CLHS 7.5.3 and DEFCLASS leave undefined.
- **A hash table is no `structure-object`,** so a method for that class doesn't apply to one. In SBCL hash tables are structures.
- **`generic-function` is not below `standard-object`,** as in the class precedence list on its page. In SBCL it is.
- **`mapcar` and the others look at the function only when they call it,** so `(mapcar 0 nil)` is `nil`. SBCL signals a `type-error`.
- **`shadowing-import` gives a symbol without a home package one,** the package it is imported into, as `import` does: the standard says it is like `import`. In SBCL the symbol stays without a home.
- **Continuing a name conflict between packages keeps the symbol that was there** and makes it a shadowing symbol. That is the only way offered; SBCL lets the user choose either symbol.
- **`unread-char` of another character than the last one read, or twice in a row, is an error,** as the standard calls it. SBCL goes back one place each time.
- **`peek-char` signals `end-of-file` when RECURSIVE-P is true, even if EOF-ERROR-P is not,** as its page says. SBCL returns EOF-VALUE.
- **`read` with a true RECURSIVE-P may be called from anywhere.** In SBCL it is a `reader-error` outside a reader macro.
- **After a mistake in the text a stream stands behind the character or name that is wrong,** which need not be the place where SBCL stopped. In both, a loop that reads on comes to an end.
- **A label such as `#1=` in `read-delimited-list` counts in one object of the list.** In SBCL it counts until the list ends.
- **On standard input `read` waits for the character after the object,** also after a `)`, because it takes one white character with it. If more text could still belong to the object, nothing is decided before it comes.
- **`*terminal-io*`, `*query-io*` and `*debug-io*` read standard input and write to standard output,** also where a program has a terminal of its own beside them.
- **`input-stream-p` of a closed stream is still true,** like `output-stream-p` in the example of `close`. In SBCL it is false.
- **`fresh-line` on a broadcast stream asks each of its streams for itself,** so a new line begins only where one is needed, and the result is that of the last stream, as the
  standard says of every operation on a broadcast stream. SBCL writes to all of them or to none.
- **`(make-pathname :directory '(:relative))` normalizes to directory `NIL` (CLHS 19.2.2.4.3).** Consequently `(pathname-match-p (make-pathname :directory '(:relative :wild)) (make-pathname :directory '(:relative)))` returns `T` (`PATHNAME-MATCH-P.4`). SBCL keeps `'(:relative)` and returns `NIL`.
- **`LOOP` final index values (`LOOP.1.40`..`LOOP.1.43`), `~F` rounding/padding at tight widths (`FORMAT.F.5`, `FORMAT.F.8`, `FORMAT.F.45`, `FORMATTER.F.45`), and strict `TYPE-OF` built-in supertypes (`TYPE-OF.1`).** The `LOOP` and `~F` results match SBCL 2.2.9 and reflect `:ansi-spec-problem` notes or CLHS 22.3.3.1's width constraint ("if permitted by the width constraint"). `TYPE-OF` returns `INTEGER`, `STRING`, `CHARACTER`, `FUNCTION`, and `STANDARD-GENERIC-FUNCTION` rather than narrower subtypes (`BIT`, `FIXNUM`, `BIGNUM`, `UNSIGNED-BYTE`, `SIMPLE-ARRAY`/`SIMPLE-BASE-STRING`/`BASE-STRING`/`SIMPLE-STRING`, `STANDARD-CHAR`, or `COMPILED-FUNCTION`); it satisfies the relaxed built-in requirement (`TYPE-OF.1-RELAXED`), whereas `TYPE-OF.1` requires `:type-of/strict-builtins`.
