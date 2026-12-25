;;; String and character literals (CLHS 2.4.5, 2.4.8.1).
;;; source is any character in characters.tsv, plain any but " and \.
;;; named-character is a name from that table in any case, including the
;;; alias Linefeed for Newline (13.1.7). Favour escapes and line breaks.
(chars special-character "\"\\")
(chars newline "
")
(define string-element (or plain newline (seq "\\" (or source special-character newline))))

;; (literal NAME SECTION LEVEL ARTERIAL GRAMMAR)
(literal string "2.4.5" required supported (seq "\"" (* string-element) "\""))
(literal character "2.4.8.1" required supported (seq "#" "\\" (or source named-character)))
