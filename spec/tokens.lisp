;;; What a token means, in base 10 and with the standard readtable. See README.md for the notation.
;;; An element is an unescaped character, with letters in upper case, or an escaped one.
;;; The first rule that matches the whole token decides.

(chars digit "0123456789")
(chars sign "+-")
(chars exponent-marker "ESFDL")                 ; 2.1.4.2
(chars extension "^_")                          ; 2.3.1.1
(chars letter "ABCDEFGHIJKLMNOPQRSTUVWXYZ")

;; Figure 2-9 (2.3.1)
(define integer (seq (? sign) (+ digit) (? ".")))
(define ratio (seq (? sign) (+ digit) "/" (+ digit)))
(define exponent (seq exponent-marker (? sign) (+ digit)))
(define float (or (seq (? sign) (* digit) "." (+ digit) (? exponent))
                  (seq (? sign) (+ digit) (? "." (* digit)) exponent)))
(define number (or integer ratio float))

;; 2.3.1.1: only these characters, no two letters together, a digit somewhere, and limits on both ends.
(define number-character (or digit sign "/" "." extension))
(define potential-number
  (all (seq (? letter) (* number-character (? letter)))
       (seq (or digit sign "." extension) (* any))
       (seq (* any) digit (* any))
       (seq (* any) (or digit letter "/" "." extension))))

;; (token NAME SECTION LEVEL ARTERIAL GRAMMAR)
(token integer "2.3.2.1.1" required integer integer)
(token ratio "2.3.2.1.2" required refused ratio)
(token float "2.3.2.2" required refused float)
(token dot "2.3.3" required reader-error ".")   ; except inside a dotted list, which is not a token's meaning
(token dots "2.3.3" required reader-error (+ "."))
(token reserved "2.3.4" permitted symbol potential-number)
(token symbol "2.3.4" required symbol (+ any))  ; `any` is every element but an unescaped colon
(token keyword-number "2.3.5" undefined keyword (seq ":" number))
(token keyword "2.3.5" required keyword (seq ":" (+ any)))
(token qualified-number "2.3.5" undefined refused (seq (+ any) ":" (? ":") (or number (+ "."))))
(token qualified "2.3.5" required reader-error (seq (+ any) ":" (? ":") (+ any))) ; no package has the name
(token leading-colons "2.3.5" undefined refused (seq ":" ":" (+ any)))
(token other-colons "2.3.5" undefined reader-error (+ (or any ":")))
