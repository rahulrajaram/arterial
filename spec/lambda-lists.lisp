;;; The ten kinds of lambda list (CLHS 3.4). See README.md for the notation.
;;; Terminals: `var` is a symbol that is neither a constant nor starts with `&`; `form` is any form;
;;; `name` is any symbol; `specializer` is a class name or (EQL form).
;;; (refused X) is standard syntax that arterial refuses.

(define init (? form (? var)))                                                        ; 3.4.1.2
(define optional (? &optional (* (or var (list var init)))))                          ; 3.4.1.2
(define rest (? &rest var))                                                           ; 3.4.1.3
(define key (? &key (* (or var (list (or var (list name var)) init)))                 ; 3.4.1.4
               (? &allow-other-keys)))
(define aux (? &aux (* (or var (list var (? form))))))                                ; 3.4.1.5

;; Destructuring (3.4.4.1): a nested lambda list may stand where a list has no other meaning.
(define pattern (or var (list destructuring)))
(define late-pattern (or var (refused (list destructuring))))                         ; 3.4.4.1.2
(define whole (? &whole late-pattern))
(define optional-pattern (? &optional (* (or var (list pattern init)))))
(define rest-pattern (? (or &rest &body) late-pattern))
(define key-pattern (? &key (* (or var (list (or var (list name pattern)) init)))
                       (? &allow-other-keys)))
;; &ENVIRONMENT may stand between any two parts, but only once.
(define environment (? (refused (seq &environment var))))
(define macro-parts
  (or (seq whole environment (* pattern) environment optional-pattern environment
           rest-pattern environment key-pattern environment aux environment)
      (seq whole environment (* pattern) environment optional-pattern environment dot var)))

;; (lambda-list KIND SECTION OPERATORS ARTERIAL GRAMMAR)
(lambda-list ordinary "3.4.1" (define-method-combination defun flet handler-case labels lambda restart-case) supported
  (seq (* var) optional rest key aux))
(lambda-list generic-function "3.4.2" (defgeneric) refused
  (seq (* var) (? &optional (* (or var (list var)))) rest
       (? &key (* (or var (list (or var (list name var))))) (? &allow-other-keys))))
(lambda-list specialized "3.4.3" (defmethod) refused
  (seq (* (or var (list var (? specializer)))) optional rest key aux))
(lambda-list macro "3.4.4" (define-compiler-macro defmacro macrolet define-setf-expander) supported
  (at-most-once &environment macro-parts))
(lambda-list destructuring "3.4.5" (destructuring-bind) supported ; so far only nested in a macro's
  (or (seq whole (* pattern) optional-pattern rest-pattern key-pattern aux)
      (seq whole (* pattern) optional-pattern dot var)))
(lambda-list boa "3.4.6" (defstruct) refused          ; as ordinary; missing defaults come from the slots
  (seq (* var) optional rest key aux))
(lambda-list defsetf "3.4.7" (defsetf) refused
  (seq (* var) optional rest key (? &environment var)))
(lambda-list deftype "3.4.8" (deftype) refused        ; as macro; a missing default is *, not NIL
  (at-most-once &environment macro-parts))
(lambda-list define-modify-macro "3.4.9" (define-modify-macro) refused
  (seq (* var) optional rest))
(lambda-list method-combination-arguments "3.4.10" (define-method-combination) refused
  (seq (? &whole var) (* var) optional rest key aux))
