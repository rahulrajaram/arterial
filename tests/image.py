#!/usr/bin/env python3
"""Checks that the ready-made library changes no answer: runs programs with and without it and compares everything they give, byte for byte.
Usage: tests/image.py [PROGRAM [FILE_OR_DIRECTORY...]], after: blood build arterial.main -o arterial. More programs come from the files, JOBS at a time.
It also checks that the library is used, that a wrong one is refused, and that writing it again changes nothing."""
import concurrent.futures as cf,glob,os,re,struct,subprocess as sp,sys,tempfile
here=os.path.dirname(os.path.abspath(__file__)); plain=os.path.abspath(sys.argv[1] if len(sys.argv)>1 else here+'/../arterial')
if not os.access(plain,os.X_OK): sys.exit('build first: blood build arterial.main -o arterial')
# The programs without the library must not find one that `arterial build` keeps apart.
os.environ['ARTERIAL_CACHE']='off'
bad=[]
def check(name,is_right):
    if not is_right: bad.append(name); print('FAIL',name)

def programs():
    """Every program of the other checks that is written down."""
    last=''
    for line in open(here+'/standard.cases'):
        if re.match(r'(F\d+ |later )?=> ',line): yield last
        elif not line.startswith('#') and line.strip(): last=line
    source,is_answer=[],False
    for line in open(here+'/reports.cases').read().split('\n'):
        if line.startswith('=> '): is_answer=True
        elif not line and is_answer: yield '\n'.join(source); source,is_answer=[],False
        elif line and not is_answer and not line.startswith('## ') and line!='later': source.append(line)
    for given in [here+'/programs',*sys.argv[2:]]:
        for f in sorted(glob.glob(given+'/**/*.lisp',recursive=True)) if os.path.isdir(given) else [given]: yield open(f,encoding='utf-8',errors='surrogateescape').read()

def results(program,name):
    out=name+'.out'
    if os.path.exists(out): os.remove(out)
    try: r=sp.run([program,'--print-values','--diagnostics',out,name],stdin=sp.DEVNULL,capture_output=True,timeout=120)
    except sp.TimeoutExpired: return 'no end'
    return r.returncode,r.stdout,r.stderr,open(out,'rb').read() if os.path.exists(out) else b''

def one(numbered):
    i,text=numbered; name=f'p{i}.lisp'
    open(name,'w',encoding='utf-8',errors='surrogateescape').write(text)
    first,second=results(plain,name),results(ready,name)
    os.remove(name); os.path.exists(name+'.out') and os.remove(name+'.out')
    if first==second: return first=='no end',''
    return False,f'{text}\n without: {first}\n with:    {second}'

with tempfile.TemporaryDirectory() as d:
    os.chdir(d); ready=d+'/ready'
    def precompile(program,out): return sp.run([program,'--precompile',out],capture_output=True,text=True)
    r=precompile(plain,ready); check(f'precompile: {r.stderr}',r.returncode==0 and not r.stdout and not r.stderr)
    if bad: sys.exit(1)
    whole=open(ready,'rb').read(); program=open(plain,'rb').read()
    size=struct.unpack('<Q',whole[-16:-8])[0]*8; start=len(whole)-16-size
    check('the program is at the start of the new file',whole[:len(program)]==program and start-len(program)<16)
    r=precompile(ready,'again'); check('one with a library writes the same again',r.returncode==0 and open('again','rb').read()==whole)
    check('a file that cannot be written',precompile(plain,d+'/no/such').returncode==2)
    # What happens with a changed file. A program that needs no library doesn't look at it.
    open('needs.lisp','w').write("(butlast '(1 2 3))"); open('none.lisp','w').write('(car (quote (1 2)))')
    def with_file(name,data):
        open(name,'wb').write(data); os.chmod(name,0o755)
        run=lambda p: (lambda r: (r.returncode,r.stdout,'ready-made library' in r.stderr))(sp.run([d+'/'+name,'--print-values',p],capture_output=True,text=True))
        return run('needs.lisp'),run('none.lisp')
    right,refused=((0,'(1 2)\n',False),(0,'1\n',False)),((3,'',True),(0,'1\n',False))
    check('the library is right',with_file('same',whole)==right)
    words=struct.unpack(f'<{size//8}Q',whole[start:-16]); at=words[3]+words[2]; records=[e for e in words[5:] if e>>32 and at==e&0xffffffff and (at:=at+(e>>32))]
    broken=bytearray(whole)
    for e in records: broken[start+((e&0xffffffff)+(e>>32)-1)*8]^=1
    check('a damaged library is refused, so it is used',with_file('broken',bytes(broken))==refused)
    # From the list of definitions to the first record.
    wrong=bytearray(whole); wrong[start+words[3]*8-8]^=1
    check('a library with a damaged name is refused',with_file('name',bytes(wrong))==refused)
    check('a library behind another program is refused',with_file('other',whole[:start]+bytes(16)+whole[start:])==refused)
    check('without its end the library is not there',with_file('cut',whole[:-8])==right)
    all_=list(programs()); jobs=int(os.environ.get('JOBS','4'))
    with cf.ThreadPoolExecutor(jobs) as pool: found=list(pool.map(one,enumerate(all_)))
    for _,what in found:
        if what: bad.append(what); print('FAIL',what[:2000])
    endless=sum(e for e,_ in found)
print(f'image: {len(all_)-endless} programs give the same with the ready-made library, {len(records)} definitions in it, {endless} without an end, {len(bad)} wrong')
sys.exit(bool(bad) or len(all_)<1000)
