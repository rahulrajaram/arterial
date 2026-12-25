;;; EVAL (CLHS 3.8). INSIDE runs in QA-RUN. Its parameter QA-LOCAL
;;; and its local function QA-READ are invisible to EVAL, but the
;;; dynamic binding of *V* is visible. INITIAL, NEW and ARG are distinct.
(define evaluation
  (or (list global (list list (list qa-read) (list eval (list quote (list qa-read)))))
      (list special (list eval (list quote *v*)))
      (list no-lexical (list eval (list quote qa-local)))
      (list computed (list eval (list list (list quote list) qa-local (list quote *v*))))
      (list several (list multiple-value-list
                          (list eval (list quote (list values *v* (list qa-read))))))
      (list nested (list eval (list quote (list eval (list quote (list qa-read))))))
      (list escape (list catch :done (list eval (list quote (list throw :done *v*))) 0))))
(define evaluate-in-function
  (seq (list defparameter *v* initial)
       (list defun qa-read (list) (list list :global *v*))
       (list defun qa-run (list qa-local)
             (list let (list (list *v* new))
                   (list flet (list (list qa-read (list) qa-local)) inside)))
       (list qa-run arg) *v*))

;; Install definitions through EVAL, then use them in later forms.
(define install
  (seq (list eval (list quote (list defun qa-pair (list x) (list list x initial))))
       (list eval (list quote (list defmacro qa-wrap (list x)
                                    (list list (list quote qa-pair) x))))
       (list qa-pair new) (list qa-wrap (list list arg)) (list eval (list quote (list qa-wrap new)))))

(program evaluation "3.8" required supported (or evaluation (list definitions install)))

;; Definitions in these programs, in places.lisp and inside other forms (3.8, 5.3). Defining a standard name is undefined (11.1.2.1.2).
(operator defun "5.3" supported (seq (or own-symbol (refused function-name)) (list ordinary) documented-body))
(operator defmacro "3.8" supported (seq (or own-symbol (refused symbol)) (list macro) documented-body))
