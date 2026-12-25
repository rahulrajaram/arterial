;;; #+ and #- (24.1.2.1, 2.4.8.17 and 2.4.8.18), the text that they leave out, and numbers in other bases (2.4.8.7 to 2.4.8.10).
;;; See README.md for the notation.

;; At first *FEATURES* holds :ARTERIAL, :COMMON-LISP, :LINUX, :UNIX and :X86-64. The names here are read as keywords. A program adds :SPICE.
(define feature (or arterial common-lisp linux unix x86-64 spice lispm sbcl ansi-cl ieee-floating-point))
(define feature-test (or feature (list not feature-test) (list and (* feature-test)) (list or (* feature-test))))

;; Texts that *READ-SUPPRESS* reads over as one expression each. No token is looked at, and a character or number may be one that no Lisp has.
(skipped "sb-ext:quit" "a:::b" ":" "1.5e3" "1/0" "...." "a\\)b" "|a)b|" "#\\)" "#\\Garbage" "#\\(x" "#*102" "#xzz" "#99r" "#:a:b" "#3#")
;; What stands before an expression and belongs to it.
(skipping "'" "`" "," ",@" ",." "#'" "#." "#3a" "#c" "#p" "#s" "#1=" "#|(|# " "#|#|\"|#|# " "; )
")
;; What stays an error where it is skipped.
(unskippable "#<a>" "#)" "# a" "')" "#')")
