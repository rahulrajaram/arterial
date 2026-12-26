;;; The syntax of the 25 special operators (CLHS 3.1.2.1.2.1) and of selected macros and functions.
;;; See README.md for the notation. Lambda lists come from lambda-lists.lisp. Terminals:
;;; `form` is an atom, a call whose arguments are forms, or a use of an operator below;
;;; `compound` is a form that is a list; `object` is anything; `symbol` is any symbol; `string` is a string;
;;; `var` is a symbol that may be bound; `tag` is a symbol or an integer; `own-var` is a `var` that isn't in COMMON-LISP,
;;; and `own-symbol` a `symbol` that isn't, because declaring one that is SPECIAL, or its type, is undefined (11.1.2.1.2).
;;; These must also be visible where they stand. The standard leaves it undefined if not: arterial refuses a `lexical` then,
;;; and calls the others a program-error.
;;; `block-name` names an enclosing block, `go-tag` a tag of an enclosing TAGBODY, `lexical` a lexical variable.
;;; `case-key` is an atom other than T and OTHERWISE.

;; Some types, compound and not; each can also head a declaration of its own (3.3.3).
(define type-name (or function-type integer fixnum t nil (list integer (? (or 0 5 7)) (? (or 0 5 7)))))
(define function-type (or function (list function (? (list (* known-or-new-type)) (? known-or-new-type)))))
(define known-or-new-type (or type-name own-symbol)) ; a symbol that names no type yet can come to name one
;; Declarations (3.3). Arterial checks their form and acts on SPECIAL only; a type is not looked at, which 3.3 permits.
(define declaration
  (* (list declare
           (* (or (list special (* own-var))
                  (list (or ignore ignorable dynamic-extent) (* (or var (list function symbol))))
                  (list type known-or-new-type (* own-var)) (list type-name (* own-var))
                  (list ftype function-type (* symbol))
                  (list (or inline notinline) (* symbol))
                  (list optimize (* (or speed (list safety 1)))))))))
(define body (seq declaration (* form)))
(define documented-body (seq declaration (? string) declaration (* form)))  ; 3.4.11
(define function-name (or symbol (list setf symbol)))
(define lambda-expression (list lambda (list ordinary) documented-body))              ; 3.1.2.1.2.4
(define local-functions (list (* (list (or symbol (refused (list setf symbol))) (list ordinary) documented-body))))
(define binding (or var (list var (? form))))
(define tagged-body (* (or tag compound)))                                            ; an atom is a tag, even NIL
(define loop-body (seq declaration tagged-body))

;; (operator NAME SECTION ARTERIAL GRAMMAR-OF-THE-ARGUMENTS)
(operator block "5.3" supported (seq symbol (* form)))
(operator catch "5.3" supported (seq form (* form)))
;; Without :EXECUTE the forms are not evaluated, nor looked at (figure 3-7).
(operator eval-when "3.8" supported
  (or (seq (list (* (or :compile-toplevel :load-toplevel compile load))) (* object))
      (seq (list (* (or :compile-toplevel :load-toplevel :execute compile load eval))) (* form))))
(operator flet "5.3" supported (seq local-functions body))
(operator function "5.3" supported (or symbol (refused (list setf symbol)) lambda-expression))
(operator go "5.3" supported go-tag)
(operator if "5.3" supported (seq form form (? form)))
(operator labels "5.3" supported (seq local-functions body))
(operator let "5.3" supported (seq (list (* binding)) body))      ; a name bound twice: undefined, refused
(operator let* "5.3" supported (seq (list (* binding)) body))     ; a name bound twice: allowed
(operator load-time-value "3.8" refused (seq form (? (or t nil))))
(operator locally "3.8" supported body)
(operator macrolet "5.3" supported (seq (list (* (list (or own-symbol (refused symbol)) (list macro) documented-body))) body))
(operator multiple-value-call "5.3" supported (seq form (* form)))
(operator multiple-value-prog1 "5.3" supported (seq form (* form)))
(operator progn "5.3" supported (* form))
(operator progv "5.3" supported (seq form form (* form)))
(operator quote "3.8" supported object)
(operator return-from "5.3" supported (seq block-name (? form)))
(operator setq "5.3" supported (* lexical form))
(operator symbol-macrolet "3.8" supported (seq (list (* (list var form))) body))
(operator tagbody "5.3" supported tagged-body)                    ; a tag used twice: undefined, an error
(operator the "3.8" supported (seq value-type form))                       ; other types: tests/standard.cases
(operator throw "5.3" supported (seq form form))
(operator unwind-protect "5.3" supported (seq form (* form)))

(operator and "5.3" supported (* form))
(operator cond "5.3" supported (* (list (+ form))))
(operator defparameter "5.3" supported (seq own-var form (? string)))
(operator defvar "5.3" supported (seq own-var (? form (? string))))
(operator dolist "6.2" supported (seq (list var form (? form)) loop-body))
(operator dotimes "6.2" supported (seq (list var form (? form)) loop-body))
(operator multiple-value-bind "5.3" supported (seq (list (* var)) form body)) ; a name bound twice: the section is silent, our choice to refuse
(operator multiple-value-list "5.3" supported form)
(operator multiple-value-setq "5.3" supported (seq (list (* lexical)) form))
(operator nth-value "5.3" supported (seq form form))
(operator or "5.3" supported (* form))
(operator prog1 "5.3" supported (seq form (* form)))
(operator with-standard-io-syntax "23.2" supported (* form))
(operator formatter "22.4" supported string)
(operator prog2 "5.3" supported (seq form form (* form)))
(operator psetq "5.3" supported (* lexical form))
(operator return "5.3" supported (? form))                        ; needs an enclosing block named NIL
(operator unless "5.3" supported (seq form (* form)))
(operator values "5.3" supported (* form))
(operator values-list "5.3" supported (* form))                   ; a function: a wrong number of arguments is an error when it runs
(operator when "5.3" supported (seq form (* form)))
