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
('to 4611686018427387903','(+ 4611686018427387902 1)','4611686018427387903','(+ 4611686018427387903 1)','integer result needs a bignum'),
('from -4611686018427387904','(- -4611686018427387903 1)','-4611686018427387904','(- -4611686018427387904 1)','integer result needs a bignum'),
('67,108,863 characters',UP+'(length (format nil "~a~a" (up 25 "x") (subseq (up 25 "x") 1)))','67108863',UP+'(length (up 26 "x"))','a string can have at most 67108863 characters'),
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
('floats, ratios','1.5','floats are not supported'),
('ratios and `/`','(/ 1 3)','/ is not supported'),
('integers beyond 63 bits','4611686018427387904','needs a bignum'),
('Arrays','(make-array 3)','MAKE-ARRAY is not supported'),
('`#(1 2)`','#(1 2)','reader macro starting with # is not supported'),
('Classes','(defclass a () ())','DEFCLASS is not supported'),
('`defgeneric`','(defgeneric g (x))','DEFGENERIC is not supported'),
('or a file','(open "x")','OPEN is not supported'),
('output to the terminal','(print 1)','only to a string stream'),
('`compile-file`','(compile-file "x")','COMPILE-FILE is not supported'),
("`rplaca`, `rplacd` and `setf` of `car` and `cdr` are missing",'(rplaca (list 1) 2)','RPLACA is not supported'),
("`rplaca`, `rplacd` and `setf` of `car` and `cdr` are missing",'(rplacd (list 1) 2)','RPLACD is not supported'),
("`rplaca`, `rplacd` and `setf` of `car` and `cdr` are missing",'(let ((x (list 1))) (setf (cdr x) 2))','SETF of a (CDR ...) place'),
("Strings can't be changed",'(let ((s "a")) (setf (char s 0) #\\b))','not supported'),
("A structure can't be redefined with other slots",'(defstruct s a) (defstruct s a b)','structure'),
]

# From the section on everyday forms: what the second column says, and a program for it.
EVERYDAY=[
('inside another form','(let () (defstruct p x))','DEFSTRUCT is supported only at top level'),
('inside another form','(let () (define-condition c (error) ()))','DEFINE-CONDITION is supported only at top level'),
('`when` or a function','(when t (defstruct p x))','DEFSTRUCT is supported only at top level'),
('`when` or a function','(defun f () (define-condition c (error) ()))','DEFINE-CONDITION is supported only at top level'),
('`defun` of a `(setf name)`','(defun (setf f) (v x) v)','DEFUN needs a symbol'),
('without `:include`','(defstruct a) (defstruct (b (:include a)))','this option of DEFSTRUCT is not supported'),
('`setf` of parts of lists','(let ((x (list 1))) (setf (car x) 2))','SETF of a (CAR ...) place'),
('strings and structures','(defstruct p x) (let ((p (make-p))) (setf (p-x p) 2))','SETF of a (P-X ...) place'),
('`loop` without clauses','(loop (return 1))','LOOP without clauses'),
('`from`','(loop for i from 1 to 3 collect i)','LOOP does not support FOR with FROM'),
('`below`','(loop for i below 3 collect i)','LOOP does not support FOR with BELOW'),
*[('`%s`'%w,"(loop for x in '(1) %s x)"%w,'this clause of LOOP is not supported: '+w.upper()) for w in ('do','while','when','sum','count','append')],
*[('`%s`'%w,'(loop %s x collect 1)'%w,'this clause of LOOP is not supported: '+w.upper()) for w in ('repeat','with')],
('`(format t "a")`','(format t "a")','only to a string stream'),
('`~f`','(format nil "~f" 1)','FORMAT does not support this directive'),('`~t`','(format nil "~t")','FORMAT does not support this directive'),
('`~<`','(format nil "~<a~>")','FORMAT does not support this directive'),('`~r` without a base','(format nil "~r" 1)','only with a base'),
('`*print-base*`','(let ((*print-base* 2)) 1)','binding the standard variable'),('`*standard-output*`','(let ((*standard-output* 1)) 1)','binding the standard variable'),
*[('`%s`'%m,m+' 1','reader macro starting with #') for m in ('#+','#-','#.','#x','#p')],
]
# What the third column says works, one program for each row that has it.
WORKS=[
('`defun` and `defmacro` anywhere','(let ((n 0)) (defun bump () (setq n (1+ n))) (defun now () n)) (defun g () (defmacro m () 5)) (when t (defun h () 7)) (g) (bump) (list (now) (m) (h) (eval-when (:execute) 8))','(1 5 7 8)'),
('only by `nreverse` and by `setf` of `getf`',"(let* ((l (list :a 1)) (m l) (k (list 1 2 3))) (setf (getf l :a) 2) (nreverse k) (list m k))",'((:A 2) (1))'),
('`defvar` and `defparameter` anywhere','(progn (defun f () 1) (defmacro m () 2)) (let ((x 3)) (defvar *a* x) (defparameter *b* x)) (list (f) (m) *a* *b*)','(1 2 3 3)'),
('`push` on a variable',"(let ((l nil) (p nil) (h (make-hash-table))) (push 1 l) (setf (getf p :a) 2 (gethash 1 h) 3) (list l p (gethash 1 h)))",'((1) (:A 2) 3)'),
('`collect` and `always`',"(list (loop for x in '(1 2) for y on '(3 4) collect (cons x y)) (loop for x in '(1 2) always x))",'(((1 3 4) (2 4)) T)'),
('`member`, `assoc`, `getf`',"(list (append '(1) '(2)) (reverse '(1 2)) (nreverse (list 1 2)) (mapcar #'1+ '(1)) (member 2 '(1 2)) (assoc 1 '((1 . 2))) (getf '(:a 1) :a))",'((1 2) (2 1) (2 1) (2) (2) (1 . 2) 1)'),
('`reduce`, `every`',"(list (length \"ab\") (subseq \"abc\" 1) (find 1 '(1)) (count 1 '(1 1)) (reduce #'+ '(1 2)) (every #'evenp '(2)))",'(2 "bc" 1 2 3 T)'),
('`mod`, `rem`, `min`, `max`','(list (+ 1 2) (- 1 2) (* 2 3) (mod -7 2) (rem -7 2) (min 1 2) (max 1 2))','(3 -1 6 1 -1 1 2)'),
('`format nil`, `with-output-to-string`','(list (format nil "~a" 1) (with-output-to-string (s) (princ 1 s)))','("1" "1")'),
('~? ~{ ~[ ~(','(format nil "~a ~s ~d ~x ~b ~o ~c ~p~*~?~{~a~}~[a~]~(A~)~&~%" 1 "a" 1 255 2 8 #\\a 2 0 "~a" (list 1) (list 1 2) 0)',''),
('Your own special variables','(defvar *v* 1) (defun g () *v*) (let ((*v* 2)) (g))','2'),
('`multiple-value-bind`',"(list (eval '(+ 1 2)) (funcall #'car '(1)) (apply #'+ '(1 2)) (multiple-value-bind (a b) (values 1 2) (list b a)))",'(3 1 3 (2 1))'),
('backquote',"(list #'car #\\a `(1 ,@(list 2)))",'(#<FUNCTION'),
]

def run(source,*options):
    """Exit status, last line of the output, and the reports; with --diagnostics these are what it wrote."""
    with tempfile.TemporaryDirectory() as d:
        open(d+'/p.lisp','w').write(source+'\n')
        try: r=sp.run([program,*options,'p.lisp'],cwd=d,capture_output=True,text=True,timeout=120)
        except sp.TimeoutExpired: return 'no end after 120 s','',''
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
for what,source,message in REFUSED:
    r=run(source); check(what,refused(r,message),r)
for what,source,message in EVERYDAY:
    r=run(source); check(what,refused(r,message),r)
# A name that stands alone in the second column is refused wherever it is called.
rows=[l.split(' | ') for l in open(here+'/../LIMITS.md').read().split('### Everyday forms')[1].splitlines() if l.startswith('| ')][2:]
# These have programs of their own above.
above={'defun','defstruct','define-condition','let','when','setf','loop','from','below','while','sum','count','append','repeat','with','format'}
for name in dict.fromkeys(n for row in rows for n in re.findall(r'`([a-z][a-z0-9*-]*|/)`',row[1])):
    if name in above: continue
    r=run(f'({name})'); check('`%s`'%name,refused(r,name.upper()+' is not supported'),r)
for what,source,want in WORKS:
    r=run(source); check(what,r[0]==0 and 'ERROR' not in r[1] and (r[1].startswith(want) or r[1]==want),r)
# Known wrong answers, as they are today. When one is repaired this fails: then its row goes from the document, and its line from here.
FAILS='(define-condition c (error) () (:report (lambda (c s) (declare (ignore c)) %s (error "x")))) (with-output-to-string (s) (ignore-errors (format s "%s" (make-condition \'c))))'
READERS='(define-condition a (error) ((m :initarg :m :reader msg))) (define-condition b (error) ((n :initarg :n :reader msg))) '
for what,source,wrong in [
    ('`(format nil "a~a" (handler-case (error "~&x") (error (c) c)))`','(format nil "a~a" (handler-case (error "~&x") (error (c) c)))','"ax"'),
    ('A report that writes `IN` and then fails',FAILS%('(princ "IN" s)','a~a'),'"a"'),
    ('An error inside `~(` and `~)`',FAILS%('','~(AB~a~)'),'"AB"'),
    ('with a slot of the same `:reader` name',READERS+"(handler-case (msg (make-condition 'a :m 1)) (error (e) (type-of e)))",'TYPE-ERROR'),
    ('called with a condition of a type made from both',READERS+"(define-condition c (a b) ()) (msg (make-condition 'c :m 1 :n 2))",'2'),
    ('that function would be replaced, too',"(defun msg (x) (list x)) "+READERS+"(handler-case (msg 5) (error (e) (type-of e)))",'TYPE-ERROR')]:
    r=run(source); check(what,r[:2]==(0,wrong),r)
NEST="(defvar *l* 'x) (dotimes (i %d) (setq *l* (list *l*))) "
DEEP="1,000 lists inside each other in a macro's lambda list"
for form in ["(eval (list 'defmacro 'm *l* 1))","(eval (list 'destructuring-bind *l* nil 1))"]:
    for n in [1002,4200,100000]: r=run(NEST%n+form); check(DEEP,refused(r,'patterns are nested more than 1000 deep'),r)
r=run(NEST%1000+"(eval (list 'destructuring-bind *l* (list 'quote *l*) ''end))"); check(DEEP,r[:2]==(0,'END'),r)
r=run('(defun k (n) (let ((l nil)) (dotimes (i n) (setq l (list l))) l)) (equal (k 1000000) (k 1000000))'); check('nested 1,000,000 deep',r[:2]==(0,'T'),r)
r=run(DOWN+'(down 9000000)'); check('show 3 calls',r[2].count('  in (DOWN ')==3 and ' more' in r[2],r)
r=run(DOWN+'(down 9000000)','--diagnostics','out'); check('or 50 in the file that `--diagnostics` writes',r[2].count('"call":"(DOWN ')==50,r)
r=run('(car 1) 2'); check('The exit status at the end is 1',r[:2]==(1,'2'),r)
r=run('(car (format nil "~300a" 1))'); check('200 characters of each value',re.search('1 {190,199}\\.\\.\\.',r[2]) is not None,r)
print(f'limits: {done} checks, {bad} failures'); sys.exit(bad>0)
