#!/usr/bin/env python3
"""Checks LIMITS.md: a program at each limit works, one beyond it ends as the document says, and the document names the number.
Usage: tests/limits.py [PROGRAM], after: blood build arterial.main -o arterial --lto full. Needs about 4 GiB of memory and a minute."""
import os,re,subprocess as sp,sys,tempfile
here=os.path.dirname(os.path.abspath(__file__)); program=os.path.abspath(sys.argv[1] if len(sys.argv)>1 else here+'/../arterial')
text=' '.join(open(here+'/../LIMITS.md').read().split())

def names(n,form='a%d'): return ' '.join(form%i for i in range(n))
def deep(n): return '('*n+')'*n
BUILD='(defun build (n) (let ((l nil)) (dotimes (i n) (setq l (cons i l))) l)) '
DOWN='(defun down (n) (if (= n 0) 0 (+ 1 (down (- n 1))))) '
UP='(defun up (n s) (dotimes (i n) (setq s (format nil "~a~a" s s))) s) '
FILL='(defun fill-it (n) (let ((h (make-hash-table))) (dotimes (i n) (setf (gethash i h) i)) (hash-table-count h))) '
AGAIN="(dotimes (i %d) (eval (list 'defun 'f (list 'x) (list '+ 'x i)))) :end"
COMPILES="(dotimes (i %d) (compile nil '(lambda (x) (+ x 1)))) :end"
MACRO="(defmacro m (n) (if (= n 0) 1 (list 'progn (list 'm (- n 1))))) (m %d)"
COUNT='(defun count-them (&rest r) (length r)) '
PACKAGES='\n'.join(f'(defpackage "Q{i}")' for i in range(4092))

# What the document says; a program at the limit and the last line it prints; one beyond it, and its error or the message of its refusal.
LIMITS=[
('1 GiB of live data',BUILD+'(consp (build 67100000))','T',BUILD+'(consp (build 67108864))','HEAP-EXHAUSTED'),
('about 2 million nested calls',DOWN+'(down 2000000)','2000000',DOWN+'(down 2200000)','STACK-EXHAUSTED'),
('500,000 symbols',"(consp '("+names(499000)+'))','T',"(consp '("+names(500000)+'))','a program can use at most 500000 symbols'),
('not even those from `gensym`','(dotimes (i 499000) (gensym)) :end',':END','(dotimes (i 500000) (gensym)) :end','a program can use at most 500000 symbols'),
('between 2 and 3 million definitions',AGAIN%2000000,':END',AGAIN%3000000,'code memory exhausted'),
('or 1 to 2 million calls of `compile`',COMPILES%1000000,':END',COMPILES%2000000,'code memory exhausted'),
('Integers of 1,048,575 bits and a sign','(let ((x (expt 2 1048574))) (list (integer-length (+ (- x 1) x)) (integer-length (- (+ (- x 1) x))) (integer-length (* -2 x))))','(1048575 1048575 1048575)','(let ((x (expt 2 1048574))) (+ x x))','an integer can have at most 1048575 bits and a sign'),
('about 315,650 digits','(= (ash -1 1048575) (* -2 (ash 1 1048574)) (* -2 (expt 2 1048574)))','T','(ash 1 1048575)','an integer can have at most 1048575 bits and a sign'),
('multiplying two half as long','(let ((x (expt 2 524287))) (= (* x x) (expt 2 1048574)))','T','(let ((x (expt 2 524288))) (* x x))','an integer can have at most 1048575 bits and a sign'),
('67,108,863 characters',UP+'(length (format nil "~a~a" (up 25 "x") (subseq (up 25 "x") 1)))','67108863',UP+'(length (up 26 "x"))','a string can have at most 67108863 characters'),
('64 MiB of text for one printed object','(defvar *s* (make-string 67108859)) (length (prin1-to-string (list *s*)))','67108863',"(prin1-to-string (list (make-string 67108863)))",'takes more than 67108864 bytes'),
('8,388,608 entries',FILL+'(fill-it 8388608)','8388608',FILL+'(fill-it 8388609)','a hash table can have at most 8388608 entries'),
('1,000 nested parentheses',f"(consp '{deep(998)})",'T',f"(consp '{deep(999)})",'forms are nested more than 1000 deep'),
('again after macros are expanded',MACRO%499,'1',MACRO%500,'forms are nested more than 1000 deep after macro expansion'),
('4,000 values that one function holds',COUNT+'(count-them'+' 1'*4000+')','4000',COUNT+'(count-them'+' 1'*4001+')','a function needs too large a frame'),
('variables, or arguments','(defun f () (let ('+names(4000,'(a%d 1)')+') 1)) (f)','1','(defun f () (let ('+names(4001,'(a%d 1)')+') 1)) (f)','a function needs too large a frame'),
('8,191 required parameters',f'(defun f ({names(8191)}) 1)','F',f'(defun f ({names(8192)}) 1)','a function can have at most 8191 required parameters'),
('8 million arguments through `apply`',BUILD+COUNT+"(apply #'count-them (build 8000000))",'8000000',BUILD+COUNT+"(apply #'count-them (build 9000000))",'STACK-EXHAUSTED'),
('64 values','(length (multiple-value-list (values'+' 1'*64+')))','64','(length (multiple-value-list (values'+' 1'*65+')))','PROGRAM-ERROR'),
('1,000 slots in a structure',f'(defstruct s {names(1000)})','S',f'(defstruct s {names(1001)})','a structure can have at most 1000 slots'),
('structure or condition',f'(define-condition c () ({names(1000,"(a%d)")}))','C',f'(define-condition c () ({names(1001,"(a%d)")}))','a condition can have at most 1000 slots'),
('4,095 packages, 4 of them',PACKAGES.rsplit('\n',1)[0],'#<PACKAGE "Q4090">',PACKAGES,'a program can have at most 4095 packages'),
('Numbers up to 100,000','(length (format nil "~100000a" 1))','100000','(length (format nil "~100001a" 1))','FORMAT supports numbers from 0 to 100000'),
]
# What the document says, and a program that is refused, with a part of the message.
REFUSED=[
('a handler that would take it is refused',DOWN+'(handler-case (down 9000000) (storage-condition () 1))','a handler that would take this is not supported'),
('a change of the packages COMMON-LISP and KEYWORD','(shadow "NEW" "CL")','a change of the package COMMON-LISP is not supported'),
('deleting or renaming these two and COMMON-LISP-USER','(delete-package "CL")','DELETE-PACKAGE of COMMON-LISP is not supported'),
('deleting or renaming these two and COMMON-LISP-USER','(rename-package "CL-USER" "ME")','another name for the package COMMON-LISP-USER is not supported'),
('a package that uses KEYWORD or itself','(use-package "KEYWORD")','a package that uses KEYWORD or itself is not supported'),
('a DEFPACKAGE form with `:size`, or again','(defpackage "P" (:use) (:size 10))','DEFPACKAGE option :SIZE is not supported'),
('or again with less than before','(progn (defpackage "P" (:use "CL")) (defpackage "P" (:use)))','with less than before'),
('`(sqrt #c(3 4))`','(sqrt #c(3 4))','SQRT of a complex number is not supported'),
('`(expt 2 #c(1 2))`','(expt 2 #c(1 2))','EXPT with a complex number for the power is not supported'),
('`(expt -8 1/3)`','(expt -8 1/3)','EXPT of a number below zero is not supported'),
('`(log -8 2)`','(log -8 2)','LOG with a base is not supported if one of the two is below zero'),
('`(log -8 2)`','(log 8 -2)','LOG with a base is not supported if one of the two is below zero'),
('shrinking storage below the end',"(let ((v (make-array 3 :adjustable t))) (make-array '(1 2) :displaced-to v) (adjust-array v 1))",'ADJUST-ARRAY would shrink below'),
('as the destination of `format`',"(format (make-array 3 :element-type 'character :fill-pointer 0) \"a\")",'FORMAT to a string is not supported'),
('first argument of a function that signals',"(error (make-array 3 :element-type 'character :fill-pointer 0))",'this operation on an array with a fill pointer is not supported'),
('Classes','(change-class 1 2)','CHANGE-CLASS is not supported'),
('once the class has instances or subclasses',"(progn (defclass a () ()) (defclass b (a) ()) (defclass a () (x)))",'other slots or superclasses for a class with instances or subclasses are not supported'),
('once the class has instances or subclasses',"(progn (defclass a () ()) (make-instance 'a) (defclass a () (x)))",'other slots or superclasses for a class with instances or subclasses are not supported'),
('`:metaclass` other than','(defclass a () () (:metaclass structure-class))','metaclass'),
('for the slots of a structure or condition',"(progn (defstruct s a) (slot-value (make-s) 'a))",'not supported'),
('a method combination other than `standard`','(defgeneric g (x) (:method-combination list))','this method combination is not supported'),
('functions of Lisp such as `print-object`','(defmethod print-object ((x integer) s) x)','methods for PRINT-OBJECT are not supported'),
('a class of its own for the function','(defgeneric g (x) (:generic-function-class foo))','this class of generic functions is not supported'),
('`open`','(open "x")','OPEN is not supported'),
('`compile-file`','(compile-file "x")','COMPILE-FILE is not supported'),
("A structure can't be redefined with other slots",'(defstruct s a) (defstruct s a b)','structure'),
]

READERS='(define-condition a (error) ((m :initarg :m :reader msg))) (define-condition b (error) ((n :initarg :n :reader msg))) '
# From the section on everyday forms: what the second column says, and a program for it.
EVERYDAY=[('closing the terminal','(close *standard-output*)','closing the terminal is not supported'),
  
('`deftype` with parameters',"(deftype n (x) (list 'integer 0 x))",'DEFTYPE with parameters is not supported'),
('`subtypep` for types so large that it takes too long',"(defun nest (n) (let ((x 'integer)) (dotimes (i n x) (setq x (list 'cons x t))))) (subtypep (nest 60000) (nest 60000))",'takes too long to find out'),
('`(setf (values ...))`','(let ((x 0) (y 1)) (setf (values x y) (values 1 2)))','SETF of a (VALUES ...) place'),
('that another condition type or a function has',READERS,'MSG cannot be a reader of B, as it is one of A already'),
('that another condition type or a function has','(defun msg (x) (list x)) '+READERS,'MSG cannot be a reader of A, as it is a function already'),
('a global symbol macro with a standard name','(define-symbol-macro car 1)','the standard name CAR cannot be a symbol macro'),
('a symbol macro twice in one form','(symbol-macrolet ((a 1) (a 2)) a)','A is defined twice in one SYMBOL-MACROLET'),
('`being`','(loop for x being the hash-keys of (make-hash-table) collect x)','LOOP does not support FOR with BEING'),
('`and` between variables','(loop with x = 1 and y = 2 return y)','this clause of LOOP is not supported: AND'),
('that comes before the first round','(loop for x in nil for y in (list x) collect y)','uses its variable X before the first round'),
('`loop-finish`','(loop (loop-finish))','LOOP-FINISH is not supported'),
('`#.` before anything but a variable with a value, a literal or a quoted object','(list #+#.(car (list :a)) 1)','#. before a form other than a variable'),
('names with characters outside ASCII',"(list 'é)",'only printable ASCII text is supported'),
('`~<...~:>`','(format nil "~<a~:>" nil)','FORMAT does not support this directive'),('`~_`','(format nil "~_")','FORMAT does not support this directive'),
('`~i`','(format nil "~i")','FORMAT does not support this directive'),('`~:t`','(format nil "~:t")','FORMAT does not support ~:T'),
('`~/name/`','(format nil "~/car/" 1)','FORMAT does not support this directive'),('a scale factor beyond 100,000','(format nil "~,,100001f" 1)','FORMAT supports a scale factor only from -100000 to 100000'),
('`*print-pretty*`',"(let ((*print-pretty* t)) (prin1-to-string '(1)))",'do not support this value of this variable: (*PRINT-PRETTY* '),
('`*modules*`','(let ((*modules* 1)) 1)','binding the standard variable'),
('a wildcard inside a name', '#P"a*"', 'a wild part of a name is not supported'),
('`upgraded-array-element-type` when the subtype test is uncertain', "(upgraded-array-element-type '(satisfies oddp))", 'array element type is uncertain'),
]
# What the third column says works, one program for each row that has it.
WORKS=[
('`upgraded-array-element-type` when the subtype test is uncertain', "(upgraded-array-element-type 'character)", 'CHARACTER'),
('`(setf (subseq ...))`','(let ((s (string-upcase "ab"))) (list (setf (subseq s 0 1) "b") s))','("b" "bB")'),
('`deftype` without parameters',"(deftype small () '(integer 0 9)) (let ((l nil)) (deftype few () '(or null (cons small few)))) (let ((l nil)) (list (typep '(1 2) 'few) (typep '(1 12) 'few) (typecase l (small 1) (few 2))))",'(T NIL 2)'),
('`defun` and `defmacro` anywhere','(let ((n 0)) (defun bump () (setq n (1+ n))) (defun now () n)) (defun g () (defmacro m () 5)) (when t (defun h () 7)) (g) (bump) (list (now) (m) (h) (eval-when (:execute) 8))','(1 5 7 8)'),
('Output to the terminal: `print`, `princ`, `write-line`, `(format t "a")` ✓','(list (print 1) (princ 2) (write-line "b") (format t "a"))','(1 2 "b" NIL)'),
('`*standard-input*`, `*standard-output*`, `*error-output*`, `*trace-output*`, `*terminal-io*`, `*query-io*`, `*debug-io*` ✓','(with-output-to-string (*standard-output*) (let ((*trace-output* *standard-output*) (*error-output* *standard-output*)) (princ 1 *error-output*) (princ 2 *trace-output*)))','"12"'),
('by `setf`, `rplaca`, `rplacd`, `push` and the like, and by `nreverse`',"(let* ((l (list :a 1)) (m l) (k (list 1 2 3))) (setf (getf l :a) 2) (nreverse k) (setf (cdr m) (list 5)) (push 6 (cdr k)) (list m k))",'((:A 5) (1 6))'),
('`defvar` and `defparameter` anywhere','(progn (defun f () 1) (defmacro m () 2)) (let ((x 3)) (defvar *a* x) (defparameter *b* x)) (list (f) (m) *a* *b*)','(1 2 3 3)'),
('slots of structures, `getf`, `get`, `symbol-plist` and `gethash`; `remf`',"(defstruct s a) (let ((l (list 1 2)) (p nil) (h (make-hash-table)) (s (make-s :a 5))) (push 0 (cadr l)) (setf (getf p :a) 2 (gethash 1 h) 3) (incf (car l)) (decf (s-a s)) (pushnew 7 p) (setf (get 'u 'x) 1 (symbol-plist 'v) (symbol-plist 'u)) (list (pop p) l p (gethash 1 h) (s-a s) (remf (symbol-plist 'v) 'x) (get 'u 'x)))",'(7 (2 (0 . 2)) (:A 2) 3 4 T 1)'),
('`loop` with or without clauses, and its other clauses',"(list (loop for x in '(1 2) for y on '(3 4) collect (cons x y)) (loop for x across \"ab\" for i from 1 below 9 always x) (loop repeat 2 for i downfrom 5 with k = 2 while i do (list i) unless nil sum (* i k) end) (loop (return 5)))",'(((1 3 4) (2 4)) T 18 5)'),
('`assoc-if`, `getf`',"(list (append '(1) '(2)) (reverse '(1 2)) (nreverse (list 1 2)) (mapcar #'1+ '(1)) (member 2 '(1 2)) (assoc 1 '((1 . 2))) (getf '(:a 1) :a))",'((1 2) (2 1) (2 1) (2) (2) (1 . 2) 1)'),
('`reduce`, `every`',"(list (length \"ab\") (subseq \"abc\" 1) (find 1 '(1)) (count 1 '(1 1)) (reduce #'+ '(1 2)) (every #'evenp '(2)))",'(2 "bc" 1 2 3 T)'),
('`mod`, `rem`, `min`, `max`','(list (+ 1 2) (- 1 2) (* 2 3) (mod -7 2) (rem -7 2) (min 1 2) (max 1 2))','(3 -1 6 1 -1 1 2)'),
('`1.5`, `1.5d0`, `float`, `coerce` to a float type',"(list 1.5 1.5d0 (float 1) (coerce 1 'double-float))",'(1.5 1.5d0 1.0 1.0d0)'),
('`floor`, `truncate`, `round`, `abs`, `expt`, `gcd`, `lcm`, `isqrt`, `logand`, `logbitp`, `ash`; `/`, which gives a ratio if something is left over: `(/ 1 3)`; `1/2`, `numerator`, `denominator`, `rational`, `rationalize`, `signum`; `sqrt`, `exp`, `log`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `sinh`, `cosh`, `tanh`, `asinh`, `acosh`, `atanh`, `cis`, `phase`; `#c(1 2)`, `complex`, `realpart`, `imagpart`, `conjugate`','(list (floor 7 2) (truncate -7 2) (round 7 2) (abs -1) (expt 2 3) (gcd 12 18) (lcm 4 6) (isqrt 17) (logand 6 3) (logbitp 1 2) (ash 1 4) (/ 6 3) (/ 1.5 2) (floor 2.5) (/ 1 3) 1/2 (numerator 2/3) (denominator 2/3) (rational 0.5) (rationalize 0.1) (signum -5) #c(1 2) (complex 1 2.0) (realpart #c(1 2)) (imagpart #c(1 2)) (conjugate #c(1 2)))','(3 -3 4 1 8 6 12 4 2 T 16 2 0.75 2 1/3 1/2 2 3 1/2 1/10 -1 #C(1 2) #C(1.0 2.0) 1 2 #C(1 -2))'),
('`make-array`, `vector`, `aref`, `svref`, `elt`, `fill`, `replace`, `make-string`, `#(1 2)`',"(list (make-array 1 :initial-element 0) (aref (vector 1 2) 1) (svref #(1 2) 0) (elt #(1 2) 1) (fill (vector 1) 3) (replace (vector 1 2) #(5)) (make-string 1 :initial-element #\\a))",'(#(0) 2 1 2 #(3) #(5 2) "a")'),
('Strings and vectors can be changed by `setf` of `aref`, `svref`, `char` and `elt`',"(let ((s (make-string 2 :initial-element #\\a)) (v (vector 1 2 1))) (setf (aref v 0) 5 (svref v 1) 6 (elt v 2) 7 (char s 1) #\\b) (list s v))",'("ab" #(5 6 7))'),
('and by `fill`, `replace` and `sort`','(let ((s (make-string 2)) (v (vector 1 2 1))) (fill s #\\a) (replace s "b") (replace v #(3)) (sort s #\'char<) (sort v #\'<) (list s v))','("ab" #(1 2 3))'),
('`nconc`, `last`, `butlast`, `mapcar`, `mapc`, `mapcan`, `maplist`, `member`, `assoc`, `assoc-if`',"(list (nconc (list 1) (list 2)) (last '(1 2)) (butlast '(1 2)) (mapc #'1+ '(1)) (mapcan #'list '(1 2)) (maplist #'car '(1 2)) (assoc-if #'oddp '((2 . 1) (1 . 2))))",'((1 2) (2) (1) (1) (1 2) (1 2) (1 . 2))'),
('`sort`, `position`, `find-if`, `remove-if-not`, `remove-duplicates`, `substitute`, `map`',"(list (sort (list 3 1 2) #'<) (position 2 '(1 2)) (find-if #'evenp '(1 2)) (remove-if-not #'evenp '(1 2)) (remove-duplicates '(1 2 1)) (substitute 3 1 '(1 2)) (map 'vector #'1+ '(1)))",'((1 2 3) 1 2 (2) (2 1) (3 2) #(2))'),
('and by `nreverse`, `nconc`, `mapcan` and `sort`',"(let* ((a (list 1)) (b (list 2)) (c (list 2 1))) (nconc a b) (sort c #'<) (mapcan #'identity (list b (list 3))) (list a b c))",'((1 2 3) (2 3) (2))'),
('`multiple-value-bind`, `complement`, `constantly`',"(list (funcall (complement #'evenp) 1) (funcall (constantly 2) 3))",'(T 2)'),
('`parse-integer`','(parse-integer "12")','12'),
('`every`, `coerce`',"(coerce '(1 2) 'vector)",'#(1 2)'),
('`format nil`, `with-output-to-string`','(list (format nil "~a" 1) (with-output-to-string (s) (princ 1 s)))','("1" "1")'),
('~? ~{ ~[ ~( ~< ~^','(format nil "~:{~1,1:^~}~a ~s ~d ~x ~b ~o ~c ~p~*~?~{~a~}~[a~]~(A~)~&~%" (list (list 1)) 1 "a" 1 255 2 8 #\\a 2 0 "~a" (list 1) (list 1 2) 0)',''),
('`formatter`, and a function wherever a format control may be ✓','(format nil "~A ~?" (format nil (formatter "~A") 1) (formatter "~A") (list 2))','"1 2"'),
('`with-standard-io-syntax`',"(let ((*print-base* 2)) (with-standard-io-syntax (prin1-to-string 5)))",'"5"'),
('binding or setting any of them ✓: only what would come out differently is refused; `*print-readably*`, `*print-escape*`, `*print-base*`, `*print-case*`, `*print-length*`, `*print-level*`, `*print-circle*`, `*read-base*`, `*read-suppress*` and the others',"(let ((*print-base* 2) (*print-pretty* t) (*read-base* 16) (*print-case* :downcase)) (list (prin1-to-string 'a) (prin1-to-string 5) (read-from-string \"a\") (let ((*print-readably* t)) (prin1-to-string #\\a)) (let ((*print-escape* nil) (*print-pretty* nil) (*print-length* 1)) (write-to-string '(\"a\" 2)))))",'("a" "101" 10 "#\\\\a" "(a ...)")'),
('`*package*` ✓','(let ((*package* (find-package "KEYWORD"))) (list (package-name *package*) (intern "A")))','("KEYWORD" :A)'),
('`#.` before a variable ✓',"(typep 5 '(integer 0 #.most-positive-fixnum))",'T'),
("`do-symbols`, `with-package-iterator` and the rest of the standard's chapter 11",'(let ((p (make-package "P"))) (export (intern "A" p) p) (use-package p) (list (do-symbols (s p) (return (symbol-name s))) (with-package-iterator (next p :external) (nth-value 2 (next))) (length (package-used-by-list p))))','("A" :EXTERNAL 1)'),
('Your own special variables','(defvar *v* 1) (defun g () *v*) (let ((*v* 2)) (g))','2'),
('`multiple-value-bind`',"(list (eval '(+ 1 2)) (funcall #'car '(1)) (apply #'+ '(1 2)) (multiple-value-bind (a b) (values 1 2) (list b a)))",'(3 1 3 (2 1))'),
('`compile` of a lambda expression or a name',"(progn (compile 'f '(lambda (x) (* x 2))) (list (funcall (compile nil '(lambda (x) (+ x 1))) 1) (f 4) (compile 'f)))",'(2 8 F)'),
('`&environment` in the lambda list of a macro',"(macrolet ((m () 1)) (macrolet ((ev (x &environment e) (macroexpand x e))) (ev (m))))",'1'),
('`macro-function`',"(progn (defmacro m (x) (list 'quote x)) (setf (macro-function 'n) (macro-function 'm)) (eval '(n a)))",'A'),
('`fboundp`, `fdefinition`',"(list (fboundp 'no-such) (funcall (fdefinition 'car) '(1)))",'(NIL 1)'),
('comments in `#\\|...\\|#`, also in each other',"'(1 #| 2 #| 3 |# 4 |# . 5 #| 6 |#)",'(1 . 5)'),
('`#+`, `#-`, `#x`','(list #+arterial 1 #-arterial 2 #xff)','(1 255)'),
('`macrolet`',"(let ((l (list 1 2))) (macrolet ((head (x) `(car ,x))) (setf (head l) 5) (list (head l) l)))",'(5 (5 2))'),
('backquote, also in another one',"(let ((x 'y)) (eval `(let ((y 5)) `(1 ,,x ,',x . ,y))))",'(1 5 Y . 5)'),
('backquote',"(list #'car #\\a `(1 ,@(list 2)))",'(#<FUNCTION'),
]

def run(source,*options,timeout=120):
    """Exit status, last line of the output, and the reports; with --diagnostics these are what it wrote."""
    with tempfile.TemporaryDirectory() as d:
        open(d+'/p.lisp','w').write(source+'\n')
        try: r=sp.run([program,'--print-values',*options,'p.lisp'],cwd=d,stdin=sp.DEVNULL,capture_output=True,text=True,timeout=timeout)
        except sp.TimeoutExpired: return f'no end after {timeout} s','',''
        report=open(d+'/out').read() if options else r.stderr
    return r.returncode,(r.stdout.splitlines() or [''])[-1],report

done=bad=0
def check(what,ok,got):
    global done,bad
    done+=1
    if what not in text: bad+=1; print(f'FAIL LIMITS.md does not say: {what}')
    if not ok: bad+=1; print(f'FAIL {what}: got {str(got)[:300]}')
def refused(r,message): return r[0]==3 and message in r[2]
for what,at,want,beyond,end in LIMITS:
    r=run(at); check(what,r[:2]==(0,want),r)
    r=run(beyond); check(what,r[:2]==(1,'ERROR '+end) if re.fullmatch('[A-Z-]+',end) else refused(r,end),r)
# The same limit of a string, met by what makes one of something else, and names that are longer than all names together may be.
ROW='67,108,863 characters'
r=run('(length (prin1-to-string (make-string 67108862)))'); check(ROW,refused(r,'a string can have at most 67108863 characters'),r)
r=run('(let ((s (make-string 33554432))) (length (symbol-name (gensym (format nil "~a~a" s (subseq s 1))))))'); check(ROW,refused(r,'a string can have at most 67108863 characters'),r)
# The longest string has 4 bytes too few, so the number that GENSYM adds needs four digits.
r=run('(dotimes (i 1000) (gensym)) (let ((s (make-string 33554431 :initial-element (code-char 128512)))) (gensym (format nil "~a~a~a" s s (code-char 128512))))'); check(ROW,refused(r,'the names of the symbols take too much memory'),r)
for what,source,message in REFUSED:
    r=run(source); check(what,refused(r,message),r)
for what,source,message in EVERYDAY:
    r=run(source); check(what,refused(r,message),r)
# A name that stands alone in the second column is refused wherever it is called.
rows=[l.split(' | ') for l in open(here+'/../LIMITS.md').read().split('### Everyday forms')[1].splitlines() if l.startswith('| ')][2:]
# These have programs of their own above.
above={'defun','defclass','slot-value','defgeneric','defmethod','defstruct','typep','find-class','subtypep','pathname','pathname-match-p','make-pathname','merge-pathnames','enough-namestring','upgraded-array-element-type','deftype','define-condition','let','when','typecase','check-type','setf','loop','for','being','and','format','make-array','adjust-array','compile','macroexpand'}
for name in dict.fromkeys(n for row in rows for n in re.findall(r'`([a-z][a-z0-9*-]*|/)`',row[1])):
    if name in above: continue
    r=run(f'({name})'); check('`%s`'%name,refused(r,name.upper()+' is not supported'),r)
for what,source,want in WORKS:
    r=run(source); check(what,r[0]==0 and 'ERROR' not in r[1] and (r[1].startswith(want) or r[1]==want),r)
NEST="(defvar *l* 'x) (dotimes (i %d) (setq *l* (list *l*))) "
DEEP="1,000 lists inside each other in a macro's lambda list"
for form in ["(eval (list 'defmacro 'm *l* 1))","(eval (list 'destructuring-bind *l* nil 1))"]:
    for n in [1002,4200,100000]: r=run(NEST%n+form); check(DEEP,refused(r,'patterns are nested more than 1000 deep'),r)
r=run(NEST%1000+"(eval (list 'destructuring-bind *l* (list 'quote *l*) ''end))"); check(DEEP,r[:2]==(0,'END'),r)
PLACE="(defvar *x* nil) (let ((p '*x*)) (dotimes (i %d) (setq p (list 'getf p ''a))) (eval (list 'setf p 1)))"
r=run(PLACE%40); check('About 40 places inside each other',r[:2]==(0,'1'),r)
r=run(PLACE%50); check('About 40 places inside each other',refused(r,'so many places inside'),r)
# A circular list of vector elements must terminate even if the vector is nested.
for source in ['#(1 . #1=(x . #1#))','#2(#(1 . #1=(x . #1#)))','#2(1 . #1=(x y . #1#))']:
    r=run(source,timeout=5)
    check('a circular list of vector elements',r[:2]==(1,'ERROR READER-ERROR'),r)
r=run("(let ((a (list 1)) (b (list 1)) (h (make-hash-table :test 'equal))) (setf (cdr a) a (cdr b) b (gethash a h) 1) (gethash b h))"); check('Ends the comparison of circular keys',refused(r,'circular or share too many parts'),r)
r=run('(defun k (n) (let ((l nil)) (dotimes (i n) (setq l (list l))) l)) (equal (k 1000000) (k 1000000))'); check('nested 1,000,000 deep',r[:2]==(0,'T'),r)
r=run(DOWN+'(down 9000000)'); check('show 3 calls',r[2].count('  in (DOWN ')==3 and ' more' in r[2],r)
r=run(DOWN+'(down 9000000)','--diagnostics','out'); check('or 50 in the file that `--diagnostics` writes',r[2].count('"call":"(DOWN ')==50,r)
r=run("(let ((l (list 1 2))) (setf (cdr (cdr l)) l) (print (length (list (find 2 l) (subseq '(1 2 3) 0 2)))) (subseq l 0 3))"); check('`every`, `some` and `subseq` with an end signal a `type-error`',r[:2]==(1,'ERROR TYPE-ERROR'),r)
for form in ['(every (function identity) l)','(some (function null) l)']: r=run("(let ((l (list 1 2))) (setf (cdr (cdr l)) l) %s)"%form); check('`every`, `some` and `subseq` with an end signal a `type-error`',r[:2]==(1,'ERROR TYPE-ERROR'),r)
r=run('(car 1) 2'); check('The exit status at the end is 1',r[:2]==(1,'2'),r)
r=run('(upgraded-array-element-type)'); check('`upgraded-array-element-type` when the subtype test is uncertain',r[:2]==(1,'ERROR PROGRAM-ERROR'),r)
r=run('(pathname-match-p)'); check('PATHNAME-MATCH-P arity',r[:2]==(1,'ERROR PROGRAM-ERROR'),r)
r=run('(make-pathname)'); check('`make-pathname`',r[:2]==(0,'#P""'),r)
r=run('(make-pathname :host "REMOTE")'); check('logical `:host` or `:defaults` for `make-pathname`',refused(r,'MAKE-PATHNAME with an explicit :HOST'),r)
r=run('(progn (setf (logical-pathname-translations "LIMIT-HOST") nil) (make-pathname :name "x" :defaults (logical-pathname "LIMIT-HOST:FILE")))'); check('logical `:host` or `:defaults` for `make-pathname`',refused(r,'MAKE-PATHNAME with logical :DEFAULTS'),r)
r=run('(merge-pathnames)'); check('`merge-pathnames`',r[:2]==(1,'ERROR PROGRAM-ERROR'),r)
r=run('(namestring (merge-pathnames #P"x" #P"/a/base.txt"))'); check('`merge-pathnames`',r[:2]==(0,'"/a/x.txt"'),r)
r=run('(progn (setf (logical-pathname-translations "LIMIT-HOST") nil) (merge-pathnames (logical-pathname "LIMIT-HOST:FILE")))'); check('logical inputs to `merge-pathnames` and `enough-namestring`',refused(r,'MERGE-PATHNAMES with logical pathnames'),r)
r=run('(enough-namestring)'); check('`enough-namestring`',r[:2]==(1,'ERROR PROGRAM-ERROR'),r)
r=run('(enough-namestring #P"/a/b/file.txt" #P"/a/")'); check('`enough-namestring`',r[:2]==(0,'"b/file.txt"'),r)
r=run('(progn (setf (logical-pathname-translations "LIMIT-HOST") nil) (enough-namestring (logical-pathname "LIMIT-HOST:FILE")))'); check('logical inputs to `merge-pathnames` and `enough-namestring`',refused(r,'ENOUGH-NAMESTRING supports only physical pathnames'),r)
r=run('(car (format nil "~300a" 1))'); check('200 characters of each value',re.search('1 {190,199}\\.\\.\\.',r[2]) is not None,r)
ASKS="(defpackage p (:use cl)) (defun f () (helper)) "
r=run(ASKS+"(fboundp 'p::helper)"); q=run(ASKS+"(fboundp 'p::other)")
check('gets no warning about a missing `helper` of any other package either',r[0]==q[0]==0 and 'there is no function HELPER' not in r[2] and 'warning[undefined-function]: there is no function HELPER' in q[2],(r,q))
r=run(ASKS+"(fboundp 'p::helper) (f)"); check('An error when the code runs is still reported',r[0]==1 and 'error[undefined-function]: there is no function HELPER' in r[2],r)
print(f'limits: {done} checks, {bad} failures'); sys.exit(bad>0)
