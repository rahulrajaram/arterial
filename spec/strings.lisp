;;; String operations (CLHS 16.2, 17.3). WORD may be empty. LETTER-AT
;;; indexes NONEMPTY. FROM and TO bound a subsequence of CASED, which
;;; omits sharp s and uses only known pairs for letters (13.1.4.3).
;;; STRING-FUNCTION stands for STRING, since string is also a grammar terminal.
(chars paired "abczAZ09\"\\λéΛÉ😀")
(chars sample "abczAZ09\"\\λéΛÉß😀")
(define word (* sample))
(define cased (* paired))
(define designator (or word-value sample (list quote (or nil :mixed |aBc|))))
(define bounds (or (seq (? :start from) (? :end to)) (seq :end to :start from)))

(program strings "16.2" required supported
  (or (list char nonempty letter-at)
      (list length word-value)
      (list reverse word-value)
      (list string-function designator)
      (list stringp (or designator 42 (list list word-value) (list reverse word-value)))
      (list string-upcase case-value bounds)))
