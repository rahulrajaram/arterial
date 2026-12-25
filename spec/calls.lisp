;;; Calls of an ordinary function (CLHS 3.1.2.1.2.4, 3.4.1, 3.5.1, 5.3).
;;; Each line describes one way to call the same function. The generator supplies
;;; a name or a lambda expression, and splits the arguments before the final list.
;;; sharp-quote is #' (2.4.8.2); bare lambda as a form is the macro (3.8).
(define target (or (seq sharp-quote named) (seq sharp-quote anonymous)
                   (seq quote named) anonymous))
(define invocation
  (or (list funcall target arguments)
      (list apply target arguments final-list)
      (list anonymous arguments)))

;; (call NAME SECTION LEVEL ARTERIAL GRAMMAR)
(call invocation "3.4.1" required supported invocation)
