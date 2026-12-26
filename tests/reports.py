#!/usr/bin/env python3
"""Checks tests/reports.cases against spec/reports.md. Usage: tests/reports.py [PROGRAM], after: blood build arterial.main -o arterial.
A case marked `later` may be refused; once it gives the right report, its mark must go. Anything else is a failure."""
import collections,json,os,re,signal,subprocess as sp,sys,tempfile
here=os.path.dirname(os.path.abspath(__file__)); program=os.path.abspath(sys.argv[1] if len(sys.argv)>1 else here+'/../arterial')
# The limit is processor time, so that other work on the machine makes no difference. The clock only stops what waits for ever.
LIMITED=['bash','-c','ulimit -t 20; exec "$0" "$@"',program]
SHIFT=7
UNREAD='nothing after this place was read$|nothing (in|of) it was run$'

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
    m=re.match(r'(\d+)\b(?! more)(.*)',w); return f'{int(m[1])+by}{m[2]}' if m else w

def old_form(d):
    """One diagnostic in the notation of the cases."""
    line=d.get('form',d.get('start',[0]))[0]
    if d['code']=='reader': return [('head',f'{line}:{d["start"][1]} refused[reader]',d['message'])]
    if any(re.search(UNREAD,n) for n in d['notes']):  # what the text itself has wrong
        return [('head','%d:%d %s'%(*d['start'],d['code']),'')]
    if d['code'] in ('program-error/no-block','program-error/not-a-function','program-error/standard-name') or d['code']=='program-error' and d['start']!=d.get('form',d['start']):
        return [('head','%d:%d %s'%(*d['start'],d['code']),d['message'])]  # a malformed form, and the part of it
    message=d['message']+''.join(f' in the expansion of {m}' for m in d['expansion'])
    out=[('head',f'{line} {d.get("condition","refused")}',message)]
    if 'condition' not in d and not d['frames']: return out  # nothing was running
    for f in d['frames']: out.append(('frame',f'{line} {f["call"]}','')); line=f.get('at',[0])[0]
    out.append(('frame',f'{d["more"]+1} more' if len(d['frames'])==50 else f'{line} top level',''))
    return out

def wrong_text(d,lines,source):
    """Compares the text with the diagnostic it was made from."""
    kind='error' if d['severity']=='error' else 'refused'
    line,column=d['start']; to=d['end']
    want=[f'p.lisp:{line}:{column}: {kind}{"["+d["code"]+"]" if d["code"] else ""}: {d["message"]}']
    if lines[:1]!=want: return f'want {want[0]}, got {lines[:1]}'
    row=source[line-1] if line<=len(source) else ''
    if line==len(source) and not row: lines[1:1]=['','']  # nothing to show at the end of the text
    end=to[1] if to[0]==line else len(row)+1
    marks=' '*(column-1)+'^'*max(end-column,1)+(' '+d['label'] if 'label' in d else '')
    if row and len(row)<=120 and '\t' not in row and lines[1:3]!=[f'  {line} | {row}',f'  {" "*len(str(line))} | {marks}']: return f'wrong excerpt: {lines[1:3]}'
    tail=[f'  help: {d["help"]}'] if 'help' in d else []
    tail+=[f'  note: found in the expansion of {m}' for m in d['expansion']]+[f'  note: {n}' for n in d['notes']]
    tail+=[f'  in {f["call"]}, called at '+':'.join(map(str,f['at']))+(f', {f["times"]} times in a row' if 'times' in f else '') for f in d['frames'][:3]]
    more=d['more']+sum(f.get('times',1) for f in d['frames'][3:])
    if more: tail.append(f'  {more} more')
    return '' if lines[3:]==tail else f'want {tail}, got {lines[3:]}'

advised=0
def bad_advice(source,events):
    """Follows each piece of advice on a name: with the advised text in place of the marked one, the same must not be said of it again, and arterial must not refuse the program for it."""
    global advised
    for g in events:
        text=g.get('help',''); (line,column),(last,end)=g.get('start',(0,0)),g.get('end',(0,0))
        m=re.search(r'did you mean (.+?)(?:, (?:a|the) .*)?\?$|has a (?:function|macro) of this name: (.+)$|to leave the function: `(.+)(?<! \.\.\.\))`$|as a value it is written (.+)$|to call the function it holds: \((funcall) ',text,re.S)
        if not m or line!=last: continue
        advised+=1; row=source[line-1]; old=row[column-1:end-1]; new=next(x for x in m.groups() if x)
        changed=source[:line-1]+[row[:column-1]+(new+' '+old if new=='funcall' else new)+row[end-1:]]+source[line:]
        if new==old: return f'advises what is there: {text}'
        with tempfile.TemporaryDirectory() as d:
            open(d+'/p.lisp','w').write('\n'.join(changed)); sp.run(LIMITED+['--diagnostics','out','p.lisp'],cwd=d,stdin=sp.DEVNULL,capture_output=True,timeout=120)
            again=[e for e in map(json.loads,open(d+'/out')) if e.get('start')==g['start'] and e['code']==g['code'] or e.get('severity')=='refused' and not any(o.get('severity')=='refused' for o in events)]
        if again: return f'{text!r} does not help: {again[0]["message"]}'
    return ''

def report(source,printed):
    """The reports in the notation of the cases, or None when there is none; and what was wrong with their form."""
    source=source+['']
    with tempfile.TemporaryDirectory() as d:
        open(d+'/p.lisp','w').write('\n'.join(source))
        try: r=sp.run(LIMITED+['--print-values','--diagnostics','out','p.lisp'],cwd=d,stdin=sp.DEVNULL,capture_output=True,text=True,timeout=120)
        except sp.TimeoutExpired: return None,'no end after 120 s'
        if r.returncode in (-signal.SIGXCPU,-signal.SIGKILL): return None,'no end after 20 s of processor time'
        events=[json.loads(l) for l in open(d+'/out')] if os.path.exists(d+'/out') else []
    printed.extend(r.stdout.splitlines())
    failed=any(l.startswith('ERROR ') for l in r.stdout.splitlines())
    if r.returncode!=3 and r.returncode!=failed: return None,f'exit status {r.returncode}, but {"an" if failed else "no"} error was printed'
    if not events or events[0]['event']!='run' or any(e['event'] not in('diagnostic','withdrawn') for e in events[1:]): return None,'the file of diagnostics is not as described'
    open_={}
    for e in events[1:]:
        if e['event']=='withdrawn':
            if e['id'] not in open_: return None,f'withdraws {e["id"]}, which is not open'
            name=open_[e['id']]['message'].removeprefix('there is no function ')
            if e['reason']=='defined' and any(f'so {name} is not defined' in n['notes'] for n in events[1:events.index(e)] if n['event']=='diagnostic'): return None,f'says that {name} is defined, though its definition failed'
            del open_[e['id']]
        elif e['severity']=='warning': open_[e['id']]=e
    given=[e for e in events[1:] if e['event']=='diagnostic' and e['severity']!='warning']
    if (given[-1]['severity']=='refused' if given else False)!=(r.returncode==3): return None,f'exit status {r.returncode} does not go with the report'
    texts=[]
    for l in r.stderr.splitlines():
        if l.startswith('p.lisp:'): texts.append([])
        if not texts: return None,'not a report: '+l
        texts[-1].append(l)
    # Errors that follow from a failed definition have no text of their own, but one line for each definition.
    followers=[g for g in given if 'caused_by' in g]; seen=[g for g in given if 'caused_by' not in g]
    lines=[t for t in texts if re.match(r'p\.lisp: \d+ later form',t[0])]
    # One line for each name and the error that left it undefined, with how many forms there are.
    groups=collections.Counter((re.sub(r'^there is no function |^the variable | has no value$','',g['message']),*g['caused_by']) for g in followers)
    told=collections.Counter()
    for t in lines:
        m=re.match(r'p\.lisp: (\d+) later forms? failed only because (.+) is not defined \(see (\d+):(\d+)\)',t[0])
        if not m: return None,'not as described: '+t[0]
        told[(m[2],int(m[3]),int(m[4]))]+=int(m[1])
    if told!=groups or len(lines)!=len(groups): return None,f'the errors that follow from others are {dict(groups)}, but the text says {lines}'
    warned=[t for t in texts if re.match(r'p\.lisp:\d+:\d+: warning\[',t[0])]
    is_cut=r.returncode==3 or bool(given) and any(re.search(UNREAD,n) for n in given[-1]['notes'])
    want=[] if is_cut else [f'p.lisp:{w["start"][0]}:{w["start"][1]}: warning[{w["code"]}]: {w["message"]}' for w in open_.values()]
    if is_cut and open_: return None,f'the rest was not read, but the file keeps the warnings {list(open_.values())}'
    if sorted(t[0] for t in warned)!=sorted(want): return None,f'want the warnings {want}, got {warned}'
    # The value lines still have every error.
    for c in {g['condition'] for g in followers}:
        if sum(l.startswith('ERROR '+c) for l in printed)<sum(g['condition']==c for g in followers): return None,f'errors that follow from others are missing in the output: {printed}'
    texts=[t for t in texts if t not in lines and t not in warned]; given_text=seen
    if len(texts)!=len(given_text): return None,f'{len(texts)} reports as text, {len(given_text)} in the file'
    for g,t in zip(given_text,texts):
        if w:=wrong_text(g,t,source): return None,w
    if w:=bad_advice(source,events[1:]): return None,w
    return [x for g in given for x in old_form(g)] or None,''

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
    values=[w[7:] for w in want if w.startswith('prints ')]; want=[w for w in want if not w.startswith('prints ')]
    for by in (0,SHIFT):
        printed=[]; got,fault=report(['']*by+source,printed)
        if values and not fault and printed!=values: fault=f'want the output {values}, got {printed}'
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
if not advised: bad+=1; print('FAIL no advice was tried')
print(f'reports: {right} right, {advised} pieces of advice followed, {later} not given yet, {bad} wrong')
sys.exit(bad>0 or right+later==0)
