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

(program places "5.1.1.1" required refused
  (or (list modification location update)
      (list branch dispatch test-key)
      (list predicate comparison)))

;; Argument grammars for the generated subset (5.3, 12.2).
(define target-place (or var (list (or car cdr qa-head) form) (list nth form form)))
(operator setf "5.3" refused (* target-place form))
(operator push "14.2" refused (seq form target-place))
(operator pop "14.2" refused target-place)
(operator incf "12.2" refused (seq target-place (? form)))
(operator decf "12.2" refused (seq target-place (? form)))
(operator case "5.3" refused (seq form (* (list object (* form)))))
(operator ecase "5.3" refused (seq form (* (list object (* form)))))
(operator eql "5.3" refused (seq form form))
(operator evenp "12.2" refused form)
(operator oddp "12.2" refused form)
(operator max "12.2" refused (+ form))
(operator min "12.2" refused (+ form))
