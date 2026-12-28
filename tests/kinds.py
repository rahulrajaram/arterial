#!/usr/bin/env python3
"""For one object of every kind there is: CLASS-OF, TYPE-OF and TYPEP agree, and the class is the one that CLHS 4.3.7 and the pages of the types give.
Usage: tests/kinds.py. RUN is the program under test, ./arterial by default. The kinds come from src: one without a line below, or a line without one, is a failure."""
import os,re,subprocess,sys,tempfile
top=os.path.dirname(os.path.abspath(__file__))+'/..'; exe=os.environ.get('RUN',top+'/arterial'); INNER='no program sees one'; NONE='it has no class'
KINDS={ # the constant: pairs of an object and its class, or why there are none
 'TAG_CONS':[("(cons 1 2)",'cons'),("'(quote a)",'cons')],
 'TAG_SYMBOL':[("'a",'symbol'),(":a",'symbol'),("nil",'null'),("t",'symbol'),("(make-symbol \"A\")",'symbol')],
 'KIND_SYMBOL':[("(gensym)",'symbol')],
 'TAG_FUNCTION':[("#'car",'function'),("#'f",'function')],
 'KIND_FUNCTION':[("(let ((x 1)) (lambda () (setq x 2)))",'function'),("#'g",'standard-generic-function'),("#'cs-a",'standard-generic-function')],
 'TAG_OBJECT':[("(expt 2 80)",'integer')],
 'KIND_INTEGER':[("(- (expt 2 80))",'integer'),("5",'integer'),("most-negative-fixnum",'integer')],
 'KIND_NUMBER':[("1d0",'double-float'),("2/3",'ratio')],
 'CHARACTER':[("#\\a",'character'),("#\\Newline",'character')],
 'SINGLE_FLOAT':[("1.5",'single-float'),("0.0",'single-float')],
 'KIND_STRING':[("\"abc\"",'string'),("(make-string 0)",'string')],
 'KIND_VECTOR':[("#(1 2)",'vector'),("(vector)",'vector')],
 'KIND_RAW':[("#*101",'bit-vector'),("#*",'bit-vector'),("(make-array 70 :element-type 'bit)",'bit-vector'),("(bit-not #*01)",'bit-vector')],
 'KIND_FILLED_STRING':[("(make-array 3 :element-type 'character :fill-pointer 1)",'string')],
 'KIND_FILLED_VECTOR':[("(make-array 3 :fill-pointer 1)",'vector'),("(make-array 3 :element-type 'bit :fill-pointer 1)",'bit-vector')],
 'KIND_PACKAGE':[("*package*",'package')],
 'KIND_TABLE':[("(make-hash-table)",'hash-table'),("(make-hash-table :test 'equalp)",'hash-table')],
 'KIND_STRUCTURE':[("(make-s)",'s'),("(make-s2)",'s2'),("(make-condition 'error)",'error'),("(make-condition 'c)",'c')],
 'own STREAM':[("(make-string-output-stream)",'string-stream'),("(make-string-input-stream \"a\")",'string-stream'),("*standard-output*",'stream')],
 'own PATHNAME':[('#P"file.txt"','pathname')],
 'own LOGICAL-PATHNAME':[('(progn (setf (logical-pathname-translations "KIND-HOST") nil) (logical-pathname "KIND-HOST:FILE.TXT.1"))','logical-pathname')],
 'own RESTART':[("(with-simple-restart (r \"r\") (find-restart 'r))",'restart')],
 'own READTABLE':[("*readtable*",'readtable'),("(copy-readtable)",'readtable')],
 'own RANDOM-STATE':[("*random-state*",'random-state'),("(make-random-state t)",'random-state')],
 'own STANDARD-OBJECT':[("(make-instance 'cs)",'cs'),("(make-instance 'cs2)",'cs2'),("(find-class 'cs)",'standard-class'),("(find-class 'cons)",'built-in-class'),("(find-class 's)",'structure-class'),("(find-class 'standard-class)",'standard-class'),
                  ("(car (compute-applicable-methods #'g '(1)))",'standard-method'),("(find-method #'cs-a nil (list (find-class 'cs)))",'standard-method')],
 'own PPRINT-DISPATCH-TABLE':NONE,'own ENVIRONMENT':NONE,"own ARRAY":[("(make-array nil :initial-element 1)",'array'),("#2A((1 2))",'array'),("(make-array '(1 2) :element-type 'bit)",'array')],
 'KIND_BYTES':INNER,'KIND_BOX':INNER,'KIND_STORE':INNER,'KIND_EXIT':INNER,'TAG_FORWARDED':INNER,'TAG_HEADER':INNER}
def constants(file,pattern): return {m[1]:int(m[2]) for m in re.finditer(r'(?m)^const (%s): u64 = (\d+)'%pattern,open(f'{top}/src/{file}.blood').read())}
found=set(constants('object','TAG_[A-Z]+|KIND_[A-Z_]+|CHARACTER|SINGLE_FLOAT'))
text=open(f'{top}/src/structures.blood').read(); own=re.findall(r'OwnType \{ name: "([A-Z-]+)"',text) # those without a name are free
found|={'own '+n for n in own}
bad=[f'{n}: a kind of object without a line in tests/kinds.py' for n in sorted(found-set(KINDS))]+[f'{n}: a line without such a kind' for n in sorted(set(KINDS)-found)]
if len(found)<25: bad.append(f'only {len(found)} kinds found')
PRE='''(defstruct s x) (defstruct (s2 (:include s))) (define-condition c (error) ()) (defclass cs () ((a :reader cs-a))) (defclass cs2 (cs) ())
(defun f (x) x) (defgeneric g (x)) (defmethod g (x) x)
(defun check (text o want all)
  (let ((class (class-of o)) (type (type-of o)))
    (unless (eq (class-name class) want) (format t "~A: CLASS-OF gives ~S, not ~S~%" text class want))
    (unless (and (typep o class) (typep o want) (typep o type)) (format t "~A: it is none of its own type ~S or class ~S~%" text type class))
    (unless (equal (multiple-value-list (subtypep type want)) '(t t)) (format t "~A: TYPE-OF gives ~S, which is not known to be below ~S~%" text type want))
    (dolist (n all)
      (unless (eq (typep o n) (subtypep class n)) (format t "~A: TYPEP and SUBTYPEP differ on ~S~%" text n))
      (unless (eq (typep o n) (typep o (find-class n))) (format t "~A: ~S and its class are two types~%" text n)))))
'''
rows=[(o,w) for v in KINDS.values() if isinstance(v,list) for o,w in v]
extra='t number real rational list sequence array structure-object standard-object condition class generic-function method'.split()
names=' '.join(dict.fromkeys([w for _,w in rows]+extra))
def run(text):
    with tempfile.NamedTemporaryFile('w',suffix='.lisp') as t:
        t.write(text); t.flush(); r=subprocess.run([exe,t.name],capture_output=True,text=True,stdin=subprocess.DEVNULL,timeout=60); return r
q=lambda s:'"'+s.replace('\\','\\\\').replace('"','\\"')+'"'
r=run(PRE+'\n'.join(f"(check {q(o)} {o} '{w} '({names}))" for o,w in rows)+'\n(format t "end~%")')
if r.returncode or r.stdout!='end\n': bad.append(f'exit {r.returncode}\n{r.stdout}{r.stderr}')
# What has no class is refused by name, so that a program never takes it for something else.
for form in ['*print-pprint-dispatch*']:
    for f in ['class-of','type-of']:
        r=run(f'(print ({f} {form}))')
        if r.returncode!=3 or f'{f.upper()} is not supported for' not in r.stderr: bad.append(f'{f} of {form}: exit {r.returncode} {r.stdout}{r.stderr}')
# ENVIRONMENT is an internal built-in class (#:ENVIRONMENT); TYPE-OF, CLASS-OF, TYPEP and SUBTYPEP must agree on it.
r=run('(macrolet ((m (&environment e) (list (quote print) (list (quote quote) (list (eq (type-of e) (class-name (class-of e))) (typep e (type-of e)) (typep e (class-of e)) (subtypep (class-of e) (quote t))))))) (m))')
if r.returncode or r.stdout.strip()!='(T T T T)': bad.append(f'environment type/class consistency: exit {r.returncode} {r.stdout}{r.stderr}')
print('\n'.join(bad) if bad else f'kinds: {len(rows)} objects of {len(found)} kinds have one class'); sys.exit(bool(bad))
