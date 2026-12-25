#!/usr/bin/env python3
"""Checks tests/reports.cases against spec/reports.md. Usage: tests/reports.py [PROGRAM], after: blood build arterial.main -o arterial.
A case marked `later` may be refused; once it gives the right report, its mark must go. Anything else is a failure."""
import os,re,subprocess as sp,sys,tempfile
here=os.path.dirname(os.path.abspath(__file__)); program=os.path.abspath(sys.argv[1] if len(sys.argv)>1 else here+'/../arterial')
SHIFT=7

def cases():
    later,source,want=False,[],[]
    for line in open(here+'/reports.cases').read().split('\n')+['']:
        if line.startswith('=> '): want.append(line[3:])
        elif want and not line:
            yield later,source,want; later,source,want=False,[],[]
        elif want: sys.exit('a blank line is missing before: '+line)
        elif line.startswith('## ') or (not line and not source): pass
        elif line=='later' and not source: later=True
        else: source.append(line)
    if source: sys.exit('a program without a report: '+source[0])

def expand(want):
    """Writes out `3 (F 1) ... (F 49)`, which stands for 49 frames."""
    for w in want:
        m=re.fullmatch(r'(\d+) \((\S+) (\d+)\) \.\.\. \(\2 (\d+)\)',w)
        if m: yield from (f'{m[1]} ({m[2]} {i})' for i in range(int(m[3]),int(m[4])+1))
        else: yield w

def moved(w,by):
    if w.startswith('eof '): return f'eof {int(w[4:])+by}'
    m=re.match(r'(\d+)\b(?! more)(.*)',w); return f'{int(m[1])+by}{m[2]}' if m else w

def report(source):
    """The report in the notation of the cases, or None when there is none; and what was wrong with its form."""
    with tempfile.TemporaryDirectory() as d:
        open(d+'/p.lisp','w').write('\n'.join(source)+'\n')
        try: r=sp.run([program,'p.lisp'],cwd=d,capture_output=True,text=True,timeout=20)
        except sp.TimeoutExpired: return None,'no end after 20 s'
    failed=any(l.startswith('ERROR ') for l in r.stdout.splitlines())
    if r.returncode!=3 and r.returncode!=failed: return None,f'exit status {r.returncode}, but {"an" if failed else "no"} error was printed'
    lines=r.stderr.splitlines()
    if r.returncode==3 and len(lines)==1 and lines[0].startswith('arterial: '): return None,''  # a refusal in the old form
    if not lines: return None,''
    out=[]
    for l in lines:
        if m:=re.fullmatch(r'p\.lisp:(\d+):(\d+): reader: (.*)',l):
            e=re.search(r'the form that began on line (\d+) is not finished$',m[3]); out.append(('head',f'eof {e[1]}' if e else f'{m[1]}:{m[2]} reader',''))
        elif m:=re.fullmatch(r'p\.lisp:(\d+): ([A-Z-]+|refused): (.*)',l): out.append(('head',f'{m[1]} {m[2]}',m[3]))
        elif m:=re.fullmatch(r'  p\.lisp:(\d+): (\(.*\)|top level)',l): out.append(('frame',f'{m[1]} {m[2]}',''))
        elif m:=re.fullmatch(r'  (\d+ more)',l): out.append(('frame',m[1],''))
        else: return None,'not a report: '+l
    if any(k=='head' and ' refused' in t for k,t,_ in out)!=(r.returncode==3) and not any('reader' in t or t.startswith('eof') for _,t,_ in out):
        return out,f'exit status {r.returncode} does not go with the report'
    return out,''

def difference(want,got):
    for i in range(max(len(want),len(got))):
        if i>=len(got): return f'missing: {want[i]}'
        if i>=len(want): return f'not expected: {got[i][1]}'
        kind,text,message=got[i]
        if kind=='frame' or not re.match(r'\d+ \S',want[i]):
            if text!=want[i]: return f'want {want[i]}, got {text}'
            continue
        line,name,*value=want[i].split(' ',2)
        if text!=f'{line} {name}': return f'want {line} {name}, got {text}'
        if not value: continue
        value,_,macro=value[0].partition(' in the expansion of ')
        if not re.search(r'(?<![\w-])'+re.escape(value)+r'(?![\w-])',message): return f'{value} is not in the message: {message}'
        if message.endswith(f'in the expansion of {macro}')!=bool(macro) or 'in the expansion of' in message and not macro: return f'wrong word on expansion: {message}'
    return ''

right=later=bad=0
for mark,source,want in cases():
    want=[] if want==['none'] else list(expand(want))
    for by in (0,SHIFT):
        got,fault=report(['']*by+source)
        if got is None and not fault:
            if not want: right+=1
            elif mark: later+=1
            else: bad+=1; print('FAIL no report:',source[0])
            continue
        if mark and not fault and len(got)>=1 and ('refused' in got[0][1] or 'reader' in got[0][1]): later+=1; continue
        fault=fault or difference([moved(w,by) for w in want],got)
        if fault: bad+=1; print(f'FAIL {source[0]!r}, {by} blank lines in front: {fault}')
        elif mark: bad+=1; print('FIXED, remove `later`:',source[0])
        else: right+=1
print(f'reports: {right} right, {later} not given yet, {bad} wrong')
sys.exit(bad>0 or right+later==0)
