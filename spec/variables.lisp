;;; Lexical and special variables (CLHS 3.1.2.1.1, 3.3.4, 5.3 LET, PROGV, 10.2 SYMBOL-VALUE, SET).
;;; X and Y start with a lexical value and another dynamic one; *V* is proclaimed special. LOOK gives the three dynamic
;;; values. NUMBER stands for a new integer each time.
(define variable (or x y *v*))
(define bindings
  (or (list (list x step))
      (list (list y step) (list *v* step))
      (list (list x step) (list y step))
      (list (list *v* step) (list x step) (list y step))))
;; A free declaration changes what the name means in the body, and nothing else (3.3.4).
(define specials (? (list declare (list special (or x y (seq x y))))))
(define step
  (or (or number variable (list look))
      (list list step step)
      (list list (list look) step (list look))
      (list setq variable step)
      (list set (list quote variable) step)
      (list symbol-value (list quote variable))
      (list (or let let*) bindings specials step step)
      (list locally specials step step)
      (list progv (list quote (or (list x *v*) (list y) (list *v* x y))) (list list step step step) step)
      (list funcall (list function (list lambda (list x y) specials step step)) step step)
      (list multiple-value-bind (list y *v*) (list values step step) specials step)
      (list flet (list (list local (list x) specials step)) (list list (list local step) (list local step)))))
(program variables "3.1.2.1.1" required supported step)
