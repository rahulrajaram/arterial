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
('no floats','1.5','floats are not supported'),
('ratios','(/ 1 3)','/ is not supported'),
('integers beyond 63 bits','4611686018427387904','needs a bignum'),
('arrays or vectors','(make-array 3)','MAKE-ARRAY is not supported'),
('arrays or vectors','#(1 2)','reader macro starting with # is not supported'),
('classes and generic functions','(defclass a () ())','DEFCLASS is not supported'),
('classes and generic functions','(defgeneric g (x))','DEFGENERIC is not supported'),
('files','(open "x")','OPEN is not supported'),
('output other than to a string','(print 1)','only to a string stream'),
('compiled files','(compile-file "x")','COMPILE-FILE is not supported'),
("Strings and conses can't be changed",'(rplaca (list 1) 2)','RPLACA is not supported'),
("Strings and conses can't be changed",'(let ((s "a")) (setf (char s 0) #\\b))','not supported'),
("A structure can't be redefined with other slots",'(defstruct s a) (defstruct s a b)','structure'),
]

def run(source):
    """Exit status, last line of the output, and the reports."""
    with tempfile.TemporaryDirectory() as d:
        open(d+'/p.lisp','w').write(source+'\n')
        try: r=sp.run([program,'p.lisp'],cwd=d,capture_output=True,text=True,timeout=120)
        except sp.TimeoutExpired: return 'no end after 120 s','',''
    return r.returncode,(r.stdout.splitlines() or [''])[-1],r.stderr

done=bad=0
def check(what,ok,got):
    global done,bad
    done+=1
    if what not in text: bad+=1; print(f'FAIL LIMITS.md does not say: {what}')
    if not ok: bad+=1; print(f'FAIL {what}: got {str(got)[:300]}')
def refused(r,message): return r[0]==3 and message in r[2]
for what,at,want,beyond,end in LIMITS:
    r=run(at); check(what,r[:2]==(0,want),r)
    r=run(beyond); check(what,r[:2]==(0,'ERROR '+end) if re.fullmatch('[A-Z-]+',end) else refused(r,end),r)
for what,source,message in REFUSED:
    r=run(source); check(what,refused(r,message),r)
r=run('(defun k (n) (let ((l nil)) (dotimes (i n) (setq l (list l))) l)) (equal (k 1000000) (k 1000000))'); check('nested 1,000,000 deep',r[:2]==(0,'T'),r)
r=run(DOWN+'(down 9000000)'); check('50 calls',r[2].count('(DOWN ')==50 and ' more' in r[2],r)
r=run('(car (format nil "~300a" 1))'); check('200 characters of each value',re.search('1 {190,199}\\.\\.\\.',r[2]) is not None,r)
print(f'limits: {done} checks, {bad} failures'); sys.exit(bad>0)
