;;; Places (CLHS 5.1.1.1, 5.1.2, 5.3). Each alternative gives a kind,
;;; a place and an initializer for X. BOX evaluates to X and INDEX
;;; selects the cell holding INITIAL. Both record their evaluation.
(define location
  (or (list variable x initial)
      (list car (list car box) (list list initial 99))
      (list cdr (list cdr box) (list cons 99 initial))
      (list nth (list nth index box) indexed)
      (list nested (list car (list cdr (list car box))) (list list (list list 99 initial)))
      (list writer (list qa-head box) (list list initial 99))))
(define accessor
  (seq (list defun qa-head (list xs) (list car xs))
       (list defun (list setf qa-head) (list item xs) (list setf (list car xs) item))))

;; What arterial refuses is marked, as in forms.lisp: a program is supported if it uses no marked part.
;; VALUE records its evaluation too. The second pair of SETF reads
;; the result of the first store through the same place without notes.
(define update
  (or (list setf place value (? seen read-back))
      (list push value place)
      (list pop place)
      (list incf place (? value))
      (list decf place (? value))))

;; CLHS 5.3. NIL by itself names no keys. As a member it names one.
(define clauses
  (seq (list nil :never) (list (list nil) :null)
       (list (list 1 2) :small) (list 3 :first :last)
       (list (list t otherwise) :symbol) (list 4)))
(define dispatch
  (or (list case key-expression clauses (? (list (or t otherwise) :fallback)))
      (list ecase key-expression clauses)))
(define test-key (or nil t (list quote otherwise) 1 2 3 4 5 :miss))
;; CLHS 5.3, 12.2. A shared cons and a fresh one with the same contents.
(define comparison
  (or (list eql n (or n m))
      (list eql x (or x (list list n)))
      (list eql :a (or :a :b))
      (list eql letter-value (or letter-value n))
      (list evenp n) (list oddp n)
      (list max n (* (or n m k)))
      (list min n (* (or n m k)))))

(program places "5.1.1.1" required supported
  (or (list modification location update)
      (list branch dispatch test-key)
      (list predicate comparison)))

;; Argument grammars for the generated subset (5.3, 12.2).
;; CLHS 5.1.2.9: for any other compound form that begins with a symbol F, SETF calls (SETF F), "regardless of whether f or (setf f) is defined as a function
;; locally, globally, or not at all", after it has evaluated what stands behind F. So a form of a special operator is a place as good as one of a function
;; without a setter, and only running it is an error. `stored-special` is such a form, but THE is a place of its own (5.1.2.4). PUSH and the others also read the
;; place, with the values in it, which has to be right then: `read-special`. A literal is no place, nor is a list that doesn't begin with a symbol.
(define target-place (or lexical (list (or car cdr) form) (list own-symbol (* form)) (list nth form form)))
(define changed-place (or target-place read-special))
(operator setf "5.3" supported (* (or target-place stored-special) form))
(operator push "14.2" supported (seq form changed-place))
(operator pop "14.2" supported changed-place)
(operator incf "12.2" supported (seq changed-place (? form)))
(operator decf "12.2" supported (seq changed-place (? form)))
;; The functions that are places above, as a mutation can put a place where a form belongs.
;; A wrong number of arguments is an error only when it runs.
(operator car "14.2" supported (* form))
(operator cdr "14.2" supported (* form))
(operator nth "14.2" supported (* form))
;; In CASE, T and OTHERWISE by themselves only begin the last clause. In ECASE they would be keys like any other; refused.
(define case-keys (or case-key (list (* object))))
(operator case "5.3" supported (seq form (* (list case-keys (* form))) (? (list (or t otherwise) (* form)))))
(operator ecase "5.3" supported (seq form (* (list (or case-keys t otherwise) (* form)))))
;; Functions check the number of their arguments when the call runs (CLHS 3.5.1), so any number may be compiled.
(operator eql "5.3" supported (* form))
(operator evenp "12.2" supported (* form))
(operator oddp "12.2" supported (* form))
(operator max "12.2" supported (* form))
(operator min "12.2" supported (* form))
