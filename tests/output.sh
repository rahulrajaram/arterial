#!/usr/bin/env bash
# Checks what the program itself writes, where, and its status: with and without --print-values, and when it cannot write.
# Usage: tests/output.sh. ARTERIAL is the program under test, ./arterial by default.
set -u
cd "$(dirname "$0")/.."
program=$(realpath "${ARTERIAL:-./arterial}")
[ -x "$program" ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
cd "$tmp" || exit 2
bad=0 count=0
# check NAME STATUS OUT ERR: what the last run gave. The texts are compared with every newline.
check() {
  count=$((count + 1))
  printf '%b' "$3" >want.out; printf '%b' "$4" >want.err
  if [ $code != "$2" ] || ! cmp -s want.out out || ! cmp -s want.err err; then
    bad=$((bad + 1)); echo "FAIL $1: status $code, not $2"; diff want.out out | head -5; diff want.err err | head -5
  fi
}
# The limit is processor time, so that other work on the machine makes no difference. The clock only stops what waits for ever.
run() { : >out; : >err; (ulimit -t 20; exec timeout 120 "$program" "$@") >out 2>err; code=$?; }

printf '%s' '(princ "a") (list 1 2) (warn "w") (car 5) (princ "b")' >p.lisp
report='p.lisp:1:40: error[type-error/argument]: argument 1 of CAR must be a list, got 5
  1 | (princ "a") (list 1 2) (warn "w") (car 5) (princ "b")
    |                                        ^\n'
run p.lisp; check "without values" 1 'ab' "WARNING: w\n$report"
run --print-values p.lisp; check "with values" 1 'a\n"a"\n(1 2)\nNIL\nERROR TYPE-ERROR\nb\n"b"\n' "WARNING: w\n$report"

# Large integers and vectors.
printf '%s' '(princ (expt 2 100)) (terpri) (format t "~D ~S~%" (- (expt 10 20)) (vector "a" (expt 2 64))) (princ (vector "a" #\b))' >big.lisp
run big.lisp; check "large integers and vectors" 0 '1267650600228229401496703205376\n-100000000000000000000 #("a" 18446744073709551616)\n#(a b)' ''

# A report begins a line of its own, and a refusal keeps what was written before it.
printf '%s' "(princ \"e\" *error-output*) (car 5)" >p.lisp
run p.lisp; check "report after an open line" 1 '' 'e
p.lisp:1:33: error[type-error/argument]: argument 1 of CAR must be a list, got 5
  1 | (princ "e" *error-output*) (car 5)
    |                                 ^\n'
printf '%s' "(princ \"a\") (break 'x)" >r.lisp
run r.lisp; check "refusal" 3 'a' "r.lisp:1:13: refused: BREAK interactive debugger is not supported: X
  1 | (princ \"a\") (break 'x)
    |             ^^^^^^^^^^\n"
# So do the lines about a definition that failed, and the warnings at the end.
printf '%s\n' '(defun g () (if))' '(princ "x" *error-output*)' '(g)' '(defun h () (nowhere))' '(princ "y" *error-output*)' >g.lisp
run g.lisp; check "later errors and warnings" 1 '' 'g.lisp:1:13: warning[program-error]: IF needs a test and one or two forms
x
g.lisp:1:13: error[program-error]: IF needs a test and one or two forms
  1 | (defun g () (if))
    |             ^^^^
  note: syntax: (if TEST-FORM THEN-FORM [ELSE-FORM])
  in (G), called at 3:1
y
g.lisp:4:14: warning[undefined-function]: there is no function NOWHERE
  4 | (defun h () (nowhere))
    |              ^^^^^^^\n'

usage='usage: arterial [--print-values] [--diagnostics OUT] FILE, or arterial --explain CODE, or arterial --precompile OUT\n'
run; check "no file" 2 '' "$usage"
run --print-values; check "an option alone" 2 '' "$usage"
run --values r.lisp; check "an unknown option" 2 '' "$usage"
run -x; check "an unknown option alone" 2 '' "$usage"
run r.lisp --print-values; check "an option behind the file" 2 '' "$usage"
run --print-values --print-values r.lisp; check "an option twice" 2 '' "$usage"
run --diagnostics d.json; check "diagnostics without a program" 2 '' "$usage"
[ ! -e d.json ] || { bad=$((bad + 1)); echo "FAIL bad usage writes a file"; }
# The two options go together in either order. The file of diagnostics has the error, and never what the program writes.
echo '(princ "a") (car 5)' >b.lisp
for order in "--print-values --diagnostics d.json" "--diagnostics d.json --print-values"; do
  rm -f d.json; run $order b.lisp; : >err; check "both options: $order" 1 'a\n"a"\nERROR TYPE-ERROR\n' ''
  [ "$(grep -c '"event":"diagnostic"' d.json)$(wc -l <d.json)" = 12 ] || { bad=$((bad + 1)); echo "FAIL the diagnostics of $order"; }
done
run nothing.lisp; check "no such file" 2 '' 'arterial: cannot read nothing.lisp\n'

# What goes to a closed output is lost without an error. Its number stays taken, so that no file opened later gets the text.
echo '(princ "a") (princ "b" *error-output*)' >w.lisp
: >out; timeout 20 "$program" w.lisp >&- 2>err; code=$?; check "closed output" 0 '' b
echo '(tagbody again (go again))' >n.lisp
"$program" n.lisp <&- >&- 2>&- & pid=$!
taken() { local n; for n in 0 1 2; do [ "$(readlink /proc/$pid/fd/$n)" = /dev/null ] || return 1; done; }
for ((i = 0; i < 200; i++)); do ! taken || break; sleep 0.05; done
count=$((count + 1)); taken || { bad=$((bad + 1)); echo "FAIL closed input and outputs: $(ls -l /proc/$pid/fd)"; }
kill -KILL $pid; wait $pid 2>/dev/null
# Output that cannot be written ends the program at once.
none='arterial: the output cannot be written\n'
if [ -e /dev/full ]; then
  timeout 20 "$program" w.lisp >/dev/full 2>err; code=$?; check "full output" 2 '' "$none"
  echo '1 2' >v.lisp
  timeout 20 "$program" --print-values v.lisp >/dev/full 2>err; code=$?; check "values to a full output" 2 '' "$none"
fi
# So does a reader that has gone, by the signal or, where that is ignored, by the failure.
echo '(tagbody again (write-line "a line") (go again))' >e.lisp
{ timeout 20 "$program" e.lisp 2>/dev/null; echo $? >code; } | head -1 >out
count=$((count + 1))
case $(cat code)$(cat out) in "141a line" | "2a line") ;; *) bad=$((bad + 1)); echo "FAIL a reader that has gone: status $(cat code)" ;; esac
# A report that cannot be written changes nothing.
echo "(car 5) (princ 1) (break 'x)" >c.lisp
: >err; timeout 20 "$program" c.lisp >out 2>&-; code=$?; check "closed error output" 3 '1' ''

# So does a warning of the program, and what it writes there itself.
echo '(warn "w") (princ "x" *error-output*) (princ 1)' >c.lisp
: >err; timeout 20 "$program" c.lisp >out 2>&-; code=$?; check "warning to a closed error output" 0 '1' ''

# If both outputs lead to one place, a report begins a line there too, and all is in the order in which it was written.
printf '%s' '(princ "a") (car 5) (princ "b") (princ "c" *error-output*) (princ "d")' >o.lisp
timeout 20 "$program" o.lisp >out 2>&1; code=$?; : >err
check "both in one place" 1 'a\no.lisp:1:18: error[type-error/argument]: argument 1 of CAR must be a list, got 5
  1 | (princ "a") (car 5) (princ "b") (princ "c" *error-output*) (princ "d")
    |                  ^\nbcd' ''

if [ -e /dev/full ]; then
  # What is known is reported before the failure to write, which has a record of its own.
  echo '(unwind-protect (car 5) (princ "x"))' >u.lisp; : >out
  timeout 20 "$program" --diagnostics d.json u.lisp >/dev/full 2>err; code=$?
  check "an error before a full output" 2 '' 'u.lisp:1:22: error[type-error/argument]: argument 1 of CAR must be a list, got 5
  1 | (unwind-protect (car 5) (princ "x"))
    |                      ^\narterial: the output cannot be written\n'
  got=$(grep -o '"code":"[a-z/-]*"' d.json | tr '\n' ' '); count=$((count + 1))
  [ "$got" = '"code":"type-error/argument" "code":"output" ' ] || { bad=$((bad + 1)); echo "FAIL the record of a full output: $got"; }
  # So is what is found out while text still waits: an error, a warning, a refusal, and a name that nothing defines.
  # full NAME PROGRAM CODES ERR: runs it on one line, with that text and those codes in the file.
  full() {
    printf '%s' "$2" >full.lisp; : >out; timeout 20 "$program" --diagnostics d.json full.lisp >/dev/full 2>err; code=$?
    got=$(grep -o '"code":"[a-z/-]*"' d.json | cut -d'"' -f4 | tr '\n' ' ')
    [ "$got" = "$3" ] || { bad=$((bad + 1)); echo "FAIL the records of $1: $got"; }
    grep -v '^ ' err >lines; mv lines err; check "$1, then a full output" 2 '' "$4$none"
  }
  full "an error" '(let ((x 5)) (princ "abc") (car x))' 'type-error/argument output ' 'full.lisp:1:33: error[type-error/argument]: argument 1 of CAR must be a list, got 5\n'
  full "an error of the library" '(let ((x 5)) (princ "abc") (length x))' 'type-error/argument output ' 'full.lisp:1:36: error[type-error/argument]: argument 1 of LENGTH must be a list, a vector or a string, got 5\n'
  full "a warning" '(let ((x 5)) (princ "abc") (warn "~D is odd" x) (princ "d") (warn "not this"))' 'output ' 'WARNING: 5 is odd\n'
  full "a refusal" "(let ((x 'c)) (princ \"abc\") (eval (list 'break (list 'quote x))))" ' output ' 'full.lisp:1:29: refused: BREAK interactive debugger is not supported: C\n'
  full "a name" '(defun f () (nowhere)) (princ "abc")' 'undefined-function output ' 'full.lisp:1:14: warning[undefined-function]: there is no function NOWHERE\n'
  full "a name defined later" '(defun f () (nowhere)) (princ "abc") (defun nowhere () 1)' 'undefined-function output ' ''
  printf '%s' '(princ "b" *error-output*) (princ "a")' >m.lisp
  timeout 20 "$program" m.lisp >/dev/full 2>err; code=$?; check "the message after an open line" 2 '' 'b\narterial: the output cannot be written\n'
  timeout 20 "$program" --explain type-error >/dev/full 2>err; code=$?; check "an explanation to a full output" 2 '' "$none"
fi

# The file of diagnostics can become impossible to write later. The program waits in its first form until the text is read.
mkdir gone; echo '(dotimes (i 20000) (princ "a line")) (car 5) (car 6) (princ "end")' >k.lisp
{ timeout 20 "$program" --diagnostics gone/d.json k.lisp 2>err; echo $? >code; } | { for i in {1..500}; do [ -e gone/d.json ] && break; sleep 0.02; done; rm -r gone; tail -c 3; } >out
code=$(cat code); grep -v '^ \|error' err >err2; mv err2 err; check "diagnostics that cannot be written later" 2 'end' 'arterial: cannot write gone/d.json\n'

# Text that waits comes out first, whatever ends the program: an exhausted stack or heap, or a signal, whose status stays.
echo '(defun f (n) (+ 1 (f n))) (list (princ "before") (f 1))' >deep.lisp
run deep.lisp; : >err; check "an exhausted stack" 1 'before' ''
echo '(let ((l nil)) (princ "before") (tagbody again (setq l (cons (make-string-output-stream) l)) (go again)))' >heap.lisp
run heap.lisp; : >err; check "an exhausted heap" 1 'before' ''
# A text just under the limit of 64 MB, all in structures inside each other.
echo '(defstruct a b) (let ((x nil)) (dotimes (i 7000000) (setq x (make-a :b x))) (princ x))' >long.lisp
timeout 60 "$program" long.lisp 2>err | wc -c >out; code=${PIPESTATUS[0]}; check "a long text of structures" 0 '63000003\n' ''

# If the host itself fails, Blood ends the program. Here it runs out of memory over the text of a list that goes round through its CAR.
echo '(let ((c (list 1))) (setf (car c) c) (princ "before") (prin1-to-string c))' >trap.lisp
: >out; (ulimit -v 3350000; exec timeout 20 "$program" trap.lisp >out 2>err); code=$?
grep -q 'blood trap: arena_out_of_memory' err && : >err; check "a failure of the host" 101 'before' ''
# until_waiting PID: waits until the program runs in a loop there, by its processor time. What the shell or Python used before it became the program does not count.
until_waiting() {
  local n name now first= self=${program##*/}
  for ((n = 0; n < 400; n++)); do
    read -r name 2>/dev/null <"/proc/$1/comm" || return
    if [ "$name" = "${self:0:15}" ]; then now=$(cut -d' ' -f14 "/proc/$1/stat" 2>/dev/null) || return; first=${first:-$now}; [ $((now - first)) -lt 5 ] || return; fi
    sleep 0.02
  done
}
echo '(let ((x 1)) (princ "before") (princ "é") (tagbody again (setq x (- x)) (go again)))' >loop.lisp
for signal in HUP INT QUIT ILL TRAP ABRT BUS FPE USR1 SEGV USR2 PIPE ALRM TERM STKFLT XCPU XFSZ VTALRM PROF IO PWR SYS; do
  # A shell lets a program in the background ignore INT and QUIT, and Python ignores PIPE and XFSZ.
  : >out; : >err; python3 -c 'import os,resource,signal,sys
resource.setrlimit(resource.RLIMIT_CPU,(10,10)) # if the signal does not end it
for s in signal.valid_signals()-{signal.SIGKILL,signal.SIGSTOP}: signal.signal(s,signal.SIG_DFL)
os.execv(sys.argv[1],sys.argv[1:])' "$program" loop.lisp >out 2>err & pid=$!
  until_waiting $pid; kill -$signal $pid; { wait $pid; code=$?; } 2>/dev/null
  if grep -q '^blood crash: SIG' err; then : >err; elif [ $signal = SEGV ]; then echo 'no word of the crash' >err; fi
  check "the signal $signal" $((128 + $(kill -l $signal))) 'beforeé' ''
done
# `timeout` signals the program and then its group, so the second comes while the handler writes.
wrong=0; for n in {1..30}; do : >out; timeout -s "$([ $n -gt 20 ] && echo ALRM || echo TERM)" 0.15 "$program" loop.lisp >out 2>err; code=$?; [ "$code $(cat out err)" = "124 beforeé" ] || wrong=$((wrong + 1)); done
count=$((count + 1)); [ $wrong = 0 ] || { bad=$((bad + 1)); echo "FAIL timeout: $wrong of 30 runs lose text"; }
# Without a timer the handler does not write, as it could hang. Here no signal may be pending, and a timer needs one.
(ulimit -i 0; exec "$program" loop.lisp >out 2>err) & pid=$!
until_waiting $pid; kill -TERM $pid; { wait $pid; code=$?; } 2>/dev/null; check "no timer" 143 '' ''
# The first process of a container does not end by a signal of its own.
if unshare -Urpf true 2>/dev/null; then
  unshare -Urpf --kill-child "$program" loop.lisp >out 2>err & pid=$!
  for ((n = 0; n < 100; n++)); do child=$(cat /proc/$pid/task/$pid/children 2>/dev/null); [ -z "$child" ] || break; sleep 0.02; done
  child=${child% }; until_waiting $child; kill -TERM $child
  for ((n = 0; n < 250; n++)); do [ -e /proc/$child ] || break; sleep 0.02; done
  kill -KILL $child 2>/dev/null; { wait $pid; code=$?; } 2>/dev/null
  check "the first process of a container" 143 'beforeé' ''
else echo "SKIP the first process of a container: unshare -Urpf is not allowed here"; fi
# An ignored signal stays ignored.
(trap '' HUP; exec "$program" loop.lisp >out 2>err) & pid=$!
until_waiting $pid; kill -HUP $pid; sleep 0.1; kill -TERM $pid; { wait $pid; code=$?; } 2>/dev/null; check "an ignored signal" 143 'beforeé' ''
# Pipes that are full, and terminals. A program waits for room, whether or not the pipe makes it wait.
python3 - "$program" <<'P' || bad=$((bad + 1))
import fcntl,os,signal,subprocess as sp,sys,time
bad=0
def fail(what,got):
    global bad; bad=1; print(f'FAIL {what}: {got}')
def runs(p):
    while int(open(f'/proc/{p.pid}/stat').read().rsplit(')',1)[1].split()[11])<5: time.sleep(.02)
open('lines.lisp','w').write('(dotimes (i 50000) (write-line "a line"))')
r,w=os.pipe(); fcntl.fcntl(w,fcntl.F_SETFL,os.O_NONBLOCK)
p=sp.Popen([sys.argv[1],'lines.lisp'],stdout=w); os.close(w); time.sleep(.3); got=b''
while b:=os.read(r,65536): got+=b
if (p.wait(20),got)!=(0,b'a line\n'*50000): fail('a pipe that does not wait',(p.returncode,len(got)))
# One that a signal ends waits two seconds for room, and gets it or is killed. If it gets it, the status is that of the first signal.
for waits in (True,False):
    for reads in (True,False):
        r,w=os.pipe(); full=fcntl.fcntl(w,1032); os.write(w,b'x'*full) # F_GETPIPE_SZ
        if not waits: fcntl.fcntl(w,fcntl.F_SETFL,os.O_NONBLOCK)
        p=sp.Popen([sys.argv[1],'loop.lisp'],stdout=w); os.close(w); runs(p); p.send_signal(signal.SIGTERM); time.sleep(.2); p.send_signal(signal.SIGINT)
        got=b''
        if not reads: p.wait(20)
        while b:=os.read(r,65536): got+=b
        if (p.wait(20),got[full:])!=((-signal.SIGTERM,'beforeé'.encode()) if reads else (-signal.SIGKILL,b'')): fail('a full pipe',(waits,reads,p.returncode,got[full:]))
        os.close(r)
# On a terminal each line comes at once, and the rest when the program asks for it.
import pty
open('t.lisp','w').write('(let ((x 1)) (write-line "one") (princ "two") (tagbody again (setq x (- x)) (go again)))')
open('f.lisp','w').write('(let ((x 1)) (princ "one") (finish-output) (princ "two") (tagbody again (setq x (- x)) (go again)))')
for name,want in (('t.lisp',b'one\r\n'),('f.lisp',b'one')):
    m,s=pty.openpty(); p=sp.Popen([sys.argv[1],name],stdout=s); os.close(s); runs(p)
    os.set_blocking(m,False); got=os.read(m,999)
    p.terminate(); p.wait(20); rest=os.read(m,999)
    if (got,rest)!=(want,b'two'): fail('a terminal, '+name,(got,rest))
# A terminal whose reader takes nothing does not keep the program from ending, however long the line is.
open('w.lisp','w').write('(let ((x 1)) (dotimes (i 60000) (princ "x")) (tagbody again (setq x (- x)) (go again)))')
m,s=pty.openpty(); p=sp.Popen([sys.argv[1],'w.lisp'],stdout=s); os.close(s)
t0=time.time()
while time.time()-t0<2 and int(open(f'/proc/{p.pid}/stat').read().rsplit(')',1)[1].split()[11])<5: time.sleep(.02)
p.terminate()
try:
    if p.wait(20)!=-signal.SIGKILL: fail('a terminal that takes nothing',p.returncode)
except sp.TimeoutExpired: fail('a terminal that takes nothing','no end'); p.kill()
# A terminal can stop a program in the background that writes. Its last text comes all the same.
import termios
pid,m=pty.fork()
if pid==0:
    a=termios.tcgetattr(1); a[3]|=termios.TOSTOP; termios.tcsetattr(1,termios.TCSANOW,a)
    p=sp.Popen([sys.argv[1],'loop.lisp'],preexec_fn=os.setpgrp); runs(p); p.terminate()
    try: p.wait(10)
    except sp.TimeoutExpired: p.kill()
    os._exit(-p.returncode if p.returncode else 99)
status=os.waitstatus_to_exitcode(os.waitpid(pid,0)[1]); os.set_blocking(m,False)
try: got=os.read(m,999)
except OSError: got=b'' # nothing was written
if (status,got)!=(signal.SIGTERM,'beforeé'.encode()): fail('a terminal that stops the program',(status,got))
sys.exit(bad)
P
count=$((count + 1))

# Longer than one write, with characters of one to four bytes across its end.
echo '(defun f (n) (let ((l nil)) (dotimes (i n) (setq l (cons "aé€𝄞" l))) (format t "~{~A~}" l))) (princ (with-output-to-string (*standard-output*) (f 30001)))' >l.lisp
run l.lisp; for ((i = 0; i < 30001; i++)); do printf 'aé€𝄞'; done >want.out
count=$((count + 1)); cmp want.out out || { bad=$((bad + 1)); echo "FAIL a long text"; }

# Standard input: from a file, from a pipe that gives it in pieces, and none. A piece can end inside a character, a name, a form or a word.
cat >i.lisp <<'L'
(print (list (read-char) (peek-char) (read-line) (read) (read) (read-line) (read-char *terminal-io*) (unread-char #\é) (read-line)))
(print (list (read) (read-char) (interactive-stream-p *query-io*) (read-delimited-list #\]) (read-preserving-whitespace) (read-char)))
(print (list (read nil nil :end) (read-line nil nil :end) (read-char t nil :end) (peek-char nil nil nil :end) (read-char-no-hang nil nil :end) (listen)))
(print (list (handler-case (read) (end-of-file (c) (eq (stream-error-stream c) *standard-input*))) (streamp *standard-input*)))
L
printf 'ab c\n(1 (2)\n "a b") foo\nrest of it\néa line\na\\ b ;c\n1 |] | ] x y ' >i.txt
want='\n(#\\a #\\b "b c" (1 (2) "a b") FOO "rest of it" #\\\303\251 NIL "\303\251a line") \n(|A B| #\\; NIL (C 1 |] |) X #\\ ) \n(Y :END :END :END :END NIL) \n(T T) '
run i.lisp <i.txt; check "standard input from a file" 0 "$want" ''
run i.lisp < <(for piece in 'ab' ' c\n(1 (2' ')\n "a ' 'b") fo' 'o\nrest of' ' it\n\303' '\251a line\na\\' ' ' 'b ;' 'c\n1 |' '] |' ' ] x' ' y '; do printf "$piece"; sleep 0.05; done); check "standard input in pieces" 0 "$want" ''
echo '(print (list (handler-case (read-char) (end-of-file () :end) (stream-error () :error))))' >i.lisp
run i.lisp </; check "standard input that cannot be read" 0 '\n(:ERROR) ' ''
run i.lisp </dev/null; check "no standard input" 0 '\n(:END) ' ''
printf '\377a' >i.txt; run i.lisp <i.txt; [ $code = 3 ] || { bad=$((bad + 1)); echo "FAIL standard input that is not UTF-8: $code"; }; count=$((count + 1))
# What stands before the end of a piece can be a mistake only without the rest; and the last character of a piece can come back when the next is there.
echo '(print (list (read) (read) (read) (read-char) (read-char) (peek-char) (unread-char #\b) (read-line)))' >i.lisp
run i.lisp < <(for piece in ':' 'k cl-user:' ':a #' '\\Space ab' 'c\n'; do printf "$piece"; sleep 0.05; done); check "names in pieces" 0 '\n(:K A #\\  #\\a #\\b #\\c NIL "bc") ' ''
# A long line and a long form, in time that grows with their length.
python3 -c 'print("x" * 3000000); print("(" + "(a) " * 1000000 + ")")' >i.txt
echo '(print (list (length (read-line)) (length (read))))' >i.lisp
(ulimit -t 8; "$program" i.lisp <i.txt >out 2>err); code=$?; check "long standard input" 0 '\n(3000000 1000000) ' ''
# A terminal is asked, and nothing else.
echo '(print (list (interactive-stream-p *standard-input*) (interactive-stream-p *terminal-io*) (interactive-stream-p *standard-output*)))' >i.lisp
count=$((count + 1)); python3 - "$program" <<'P' || bad=$((bad + 1))
import subprocess as sp,sys,pty
m,s=pty.openpty(); out=sp.run([sys.argv[1],'i.lisp'],stdin=s,stdout=sp.PIPE).stdout
if out!=b'\n(T T NIL) ': print('FAIL a terminal as standard input:',out); sys.exit(1)
P
# Nothing has come yet, but it may: only reading waits.
echo '(print (list (listen) (read-char-no-hang) (clear-input))) (finish-output) (print (read-char))' >i.lisp
run i.lisp < <(sleep 0.5; printf 'a'); check "standard input that is late" 0 '\n(NIL NIL NIL) \n#\\a ' ''
# What waits is seen before the program waits.
echo '(progn (princ "name? ") (princ (read-line)) (princ " age? ") (princ (read-line)))' >i.lisp
count=$((count + 1)); python3 - "$program" <<'P' || bad=$((bad + 1))
import subprocess as sp,sys,select
p=sp.Popen([sys.argv[1],'i.lisp'],stdin=sp.PIPE,stdout=sp.PIPE); all=b''
for want,answer in ((b'name? ',b'x\n'),(b'name? x age? ',b'7\n')):
    while all!=want and select.select([p.stdout],[],[],10)[0]:
        c=p.stdout.read1(99)
        if not c: break
        all+=c
    if all!=want: print('FAIL a question before its answer:',all); p.kill(); sys.exit(1)
    p.stdin.write(answer); p.stdin.flush()
out,_=p.communicate()
if out!=b'7': print('FAIL a question before its answer:',all,out); sys.exit(1)
P
echo "output: $count checks, $bad wrong"
[ $bad = 0 ]
