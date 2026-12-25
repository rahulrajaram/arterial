# Known differences

Where the standard leaves a choice and arterial chooses otherwise than SBCL.

- **Type declarations are not checked.** SBCL treats `(declare (type fixnum x))` as an assertion and signals an
  error when a value of another type is bound to `x`. arterial accepts the declaration and ignores it. Operations
  still check their arguments, so a wrong type is reported where it matters, not where it was declared.
- **`defconstant` with another value is an error without a way to continue.** The report names both values. SBCL
  signals an error that offers to keep the old value or take the new one.
- **An exit to something that is already being left is a `control-error`.** In
  `(block a (block b (unwind-protect (return-from a 1) (return-from b 2))))` the second exit has no target any more.
  The standard leaves this undefined; SBCL lets the second exit win.
- **An error that nothing handles still ends its top-level form if a cleanup fails or tries to leave the form.** Every
  error is reported, and the form's result is the first. SBCL enters its debugger.
