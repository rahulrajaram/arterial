#!/usr/bin/env python3
"""Checks that error messages are true and that their advice works: calls the library's functions with many values, reads what the
reports say, and tries it. Usage: tests/messages.py [PROGRAM], after: blood build arterial.main -o arterial.
With SAMPLE=1 it makes only some of the calls: see `sample`. Without, it also checks that these show every kind of message.
  - The value has not got the type that is asked for; no value of another type is taken in its place; and some value of that type is.
  - With the arguments in the other order, where that is advised, neither is of the wrong type.
  - #'NAME, where that is advised, is a function; and a name that was perhaps meant is one that can be called."""
import collections,itertools,json,os,re,subprocess as sp,sys,tempfile
from concurrent.futures import ThreadPoolExecutor
here=os.path.dirname(os.path.abspath(__file__)); program=os.path.abspath(sys.argv[1] if len(sys.argv)>1 else here+'/../arterial')

# Each value with the types that it has. A number is also of the ranges that it is in, see `fits`.
VALUES={'5':'INTEGER','#c(1 2)':'NUMBER','-1':'INTEGER','0':'INTEGER','2':'INTEGER','nil':'NULL LIST SEQUENCE SYMBOL','\'a':'SYMBOL','"abc"':'STRING SEQUENCE','\'(1 2)':'LIST SEQUENCE',
  '\'(a 1)':'LIST SEQUENCE','\'(1 . 2)':'LIST SEQUENCE','\'((a . 1))':'LIST SEQUENCE','#\\a':'CHARACTER','#\'car':'FUNCTION','#\'+':'FUNCTION',
  '(make-hash-table)':'HASH-TABLE','*package*':'PACKAGE',':k':'SYMBOL','\'string':'SYMBOL','\'list':'SYMBOL','(make-condition \'error)':'CONDITION','(make-condition \'warning)':'CONDITION WARNING'}
FEW=['5','-1','0','nil','\'a','"abc"','\'(1 2)','#\\a','#\'car','\'string','\'list']
ONE='''boundp length reverse append identity string string-upcase string-downcase string-capitalize values-list car cdr 1+ 1- - first rest third second caar cddr
evenp oddp zerop plusp minusp char-code code-char char-upcase char-downcase symbol-name symbol-package copy-list nreverse hash-table-count hash-table-test clrhash
write-string write-char make-symbol intern find-package package-name find-symbol signal warn error read-from-string'''.split()
TWO='''append rem mod + * - mapcar reduce getf assoc count find search min max char char= char-equal string= string-equal string-trim string-left-trim
string-right-trim subseq member nth some every notany notevery gethash remhash maphash < concatenate = string-upcase'''.split()
THREE='append mapcar reduce getf subseq some every gethash concatenate +'.split()
KEYS={'string-upcase':(['"abc"'],'start end'),'count':(['1','\'(1 2)'],'start end'),'find':(['1','\'(1 2)'],'key test start end'),
  'reduce':(['#\'+','\'(1 2)'],'start end'),'search':(['\'(1)','\'(1 2)'],'start1 end1 start2 end2'),'string=':(['"abc"','"abc"'],'start1 end1'),
  'make-hash-table':([],'size rehash-size rehash-threshold'),'read-from-string':(['"abc"','t','nil'],'start end'),'write-string':(['"abc"','nil'],'start end')}

def calls():
    yield from ((f,(a,)) for f in ONE for a in VALUES)
    yield from ((f,c) for f in TWO for c in itertools.product(VALUES,VALUES))
    yield from ((f,c) for f in THREE for c in itertools.product(FEW,repeat=3))
    for f,(base,keys) in KEYS.items():
        keys=keys.split()
        yield from ((f,(*base,':'+k,v)) for k in keys for v in VALUES)
        yield from ((f,(*base,':'+a,v,':'+b,w)) for a,b in zip(keys,keys[1:]) if a.startswith('start') for v in('0','2','5') for w in('0','1','5'))

# From each of these, one argument at a time takes every value. The calls in MORE show what is still missing then.
FROM={2:[("#'car","'(1 2)"),('5',"'(1 2)"),('"abc"','"abc"'),('5','5'),("'(1 2)",'0'),('#\\a','#\\a'),("'a","'a")],
  3:[("#'+","'(1 2)","'(1 2)"),("'list","'(1 2)","'(1 2)"),('5','5','5'),('"abc"','0','2'),("'a",'(make-hash-table)','5')]}
MORE=[('maphash',('(make-hash-table)',"#'car")),('mapcar',("#'+","'(a 1)")),('concatenate',("'list","'(1 . 2)")),('concatenate',('nil','nil')),('gethash',('(make-hash-table)','nil')),
  ('remhash',('(make-hash-table)','nil')),('nth',('nil','nil')),('subseq',('"abc"','nil','0')),('subseq',("'((a . 1))",'nil')),('subseq',('nil','nil')),
  ('subseq',("'(1 2)",'nil','nil')),('subseq',('"abc"','nil','nil'))]

def sample(all_):
    def is_near(a,b): return sum(x!=y for x,y in zip(a,b))<2
    return [(f,a) for f,a in all_ if len(a)==1 or f in KEYS and len(a)>len(KEYS[f][0]) and a[len(KEYS[f][0])][0]==':' or any(is_near(a,b) for b in FROM.get(len(a),[])) or (f,a) in MORE]

def kind(f,r):
    """What a result says, without the value that it is about."""
    if not isinstance(r,dict): return f,r
    return f,r['code'],r.get('operator')==f.upper() and r.get('argument'),re.sub(r', got .*','',r['message'],flags=re.S),re.sub(r'\W',' ',r.get('help',''))[:30]

def fits(value,type_):
    """Whether the value is of the type: `(OR A B)`, `(INTEGER 0 3)`, `(MOD 3)` or a name."""
    has=VALUES[value].split()
    if type_=='(AND LIST (SATISFIES LIST-LENGTH))': type_='LIST' # none of the values is a circular list
    if type_.startswith('(OR '): return any(fits(value,t) for t in re.findall(r'\([^()]*\)|[^ ()]+',type_[4:-1]))
    number=int(value) if has==['INTEGER'] else None
    if m:=re.fullmatch(r'\((?:INTEGER|REAL) (\d+)(?: (\d+))?\)',type_): return number is not None and int(m[1])<=number and (not m[2] or number<=int(m[2]))
    if m:=re.fullmatch(r'\(MOD (\d+)\)',type_): return number is not None and 0<=number<int(m[1])
    return type_ in has or type_ in('NUMBER','REAL') and number is not None or type_=='LIST' and 'NULL' in has

def run(forms):
    """What became of each form, one a line: its first diagnostic, 'ok' or 'refused'."""
    parts=[forms[i:i+300] for i in range(0,len(forms),300)]
    def go(part):
        out={}
        with tempfile.TemporaryDirectory() as d:
            while part:
                open(d+'/p.lisp','w').write('\n'.join(part)+'\n')
                r=sp.run([program,'--print-values','--diagnostics','out','p.lisp'],cwd=d,stdin=sp.DEVNULL,capture_output=True,text=True,timeout=120)
                if r.returncode not in(0,1,3): sys.exit(f'exit status {r.returncode} after {len(r.stdout.splitlines())} lines, for one of: {" ".join(part)[:3000]}\n{r.stderr[-500:]}')
                by={}
                for e in map(json.loads,open(d+'/out')):
                    if e['event']=='diagnostic' and e['severity']!='warning' and 'start' in e: by.setdefault(e.get('form',e['start'])[0],e)
                last=max((n for n,e in by.items() if e['severity']=='refused'),default=len(part)+1) if r.returncode==3 else len(part)+1
                if r.returncode==3 and last>len(part): sys.exit(f'a refusal without a place, for one of: {part[0]} ...')
                for n,f in enumerate(part[:last],1): out[f]='refused' if n==last else by.get(n,'ok')
                part=part[last:]
        return out
    with ThreadPoolExecutor(6) as pool: return {f:r for o in pool.map(go,parts) for f,r in o.items()}

form=lambda f,a: f'({f} {" ".join(a)})'
bad=collections.defaultdict(list)
all_=list(dict.fromkeys(calls())); chosen=sample(all_); is_sample=os.environ.get('SAMPLE')=='1'
def results(calls):
    got=run(list(dict.fromkeys(form(*c) for c in calls))); return {c:got[form(*c)] for c in calls}
result=results(chosen if is_sample else all_)
if is_sample: # the other order too, where that is advised
    turned={(f,(a[1],a[0],*a[2:])) for (f,a),r in result.items() if isinstance(r,dict) and 'wrong order' in r.get('help','')}
    result.update(results([c for c in all_ if c in turned and c not in result]))
else:
    shown={kind(c[0],result[c]) for c in chosen}
    for c,r in result.items():
        if (k:=kind(c[0],r)) not in shown: shown.add(k); bad['the sample has no such message',str(k[1:])].append(form(*c))
near=collections.defaultdict(list)
for f,a in all_:
    for i in range(len(a)): near[f,a[:i],a[i+1:]].append(a[i])
typed=swaps=0
for (f,a),r in result.items():
    if not isinstance(r,dict): continue
    if 'wrong order' in r.get('help',''):
        swaps+=1; q=result.get((f,(a[1],a[0],*a[2:])))
        if isinstance(q,dict) and q.get('operator')==f.upper() and q.get('argument') in(1,2) and not re.search(r'\d',q.get('expected','')): bad['the other order fails too',f].append(f'{form(f,a)}: {q["message"]}')
    if not r.get('argument') or not r.get('expected') or r.get('operator')!=f.upper(): continue
    typed+=1; n=r['argument']-1; key=re.sub(r', got .*','',r['message']); t=r['expected']
    if n>=len(a) or a[n] not in VALUES: bad['there is no such argument',key].append(form(f,a)); continue
    if fits(a[n],t): bad['it has this type',key].append(form(f,a)); continue
    others=[(v,result[f,(*a[:n],v,*a[n+1:])]) for v in near[f,a[:n],a[n+1:]] if v in VALUES and (f,(*a[:n],v,*a[n+1:])) in result]
    if wrong:=[v for v,q in others if q=='ok' and not fits(v,t)]: bad['another type is taken too',key].append(form(f,(*a[:n],wrong[0],*a[n+1:])))
    right=[q for v,q in others if fits(v,t)]
    if right and len(others)==len(near[f,a[:n],a[n+1:]]) and all(isinstance(q,dict) and q.get('argument')==n+1 and q.get('operator')==f.upper() for q in right): bad['no value of this type is taken',key].append(f'{form(f,a)}: {right[0]["message"]}')

names=[n.lower() for n in re.findall(r'Definition \{ name: "([^"%]+)"',open(here+'/../src/prelude.blood').read())]
used=run([f'(list {n})' for n in names]); advised=[n for n in names if isinstance(used[f'(list {n})'],dict) and "#'" in used[f'(list {n})'].get('help','')]
for f,r in run([f"(list #'{n})" for n in advised]).items():
    if r!='ok': bad["#'NAME is no function",f].append(str(r))
slips=[n[:i]+n[i+1]+n[i]+n[i+2:] for n in names if len(n)>4 for i in(1,len(n)-3) if n[i]!=n[i+1]]; slips=[s for s in dict.fromkeys(slips) if s not in names]
meant={s:m[1] for s,r in run([f'({s})' for s in slips]).items() if isinstance(r,dict) and (m:=re.search(r'did you mean (\S+)\?',r.get('help','')))}
for f,r in run([f'({n})' for n in dict.fromkeys(meant.values())]).items():
    if isinstance(r,dict) and r['code']=='undefined-function': bad['the name that was perhaps meant has no function',f].append(r['message'])
for (what,key),l in sorted(bad.items()): print(f'FAIL {what}: {key}, {len(l)} times, such as {l[0]}')
print(f'messages: {len(result)} calls, {typed} types, {swaps} orders, {len(advised)} functions and {len(meant)} names advised, {len(bad)} wrong')
sys.exit(bool(bad) or not(typed and swaps and advised and meant))
