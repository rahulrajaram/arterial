;;; Dynamic variables and exits (CLHS 3.3.4, 3.8, 5.2, 5.3).
;;; Each alternative gives a kind, a form around INSIDE and a form to put
;;; inside the bindings. PAYLOAD records the variables before leaving.
;;; MARK and OTHER-MARK are distinct symbols. COMPUTED evaluates to MARK.
(define departure
  (or (list normal (list catch mark inside) payload)
      (list nearest (list catch mark (list list 1 (list catch computed inside))) (list throw mark payload))
      (list outer (list catch computed (list list 2 (list catch other-mark inside))) (list throw mark payload))
      (list uncaught (list catch other-mark inside) (list throw computed payload))
      (list return-from (list block done (list catch mark inside) 0) (list return-from done payload))
      (list go (list tagbody (list catch mark inside) missed out arrived) (list go out))
      (list unbound inside (list progv (list quote (list x *v*)) (list list initial) *v*))))

;; INITIAL and NEW are integers. PEEK sees the dynamic values of X and *V*.
(define rebinding
  (or (list (or let let*) (list (list x initial) (list *v* new) (list y (list peek)))
            (list declare (list special x)) observe inside)
      (list funcall (list function (list lambda (list x *v*) (list declare (list special x)) inside))
            initial new)
      (list progv (list quote (list x *v*)) (list list initial new extra) inside)))
(define crossing
  (or (list funcall (list function (list lambda (list) inside)))
      (list flet (list (list jump (list) inside)) (list jump))))

;; (program NAME SECTION LEVEL ARTERIAL GRAMMAR)
(program exits "5.2" required supported departure)
