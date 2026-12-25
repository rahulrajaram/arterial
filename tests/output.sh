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
run() { : >out; : >err; timeout 20 "$program" "$@" >out 2>err; code=$?; }

printf '%s' '(princ "a") (list 1 2) (warn "w") (car 5) (princ "b")' >p.lisp
report='p.lisp:1:40: error[type-error/argument]: argument 1 of CAR must be a list, got 5
  1 | (princ "a") (list 1 2) (warn "w") (car 5) (princ "b")
    |                                        ^\n'
run p.lisp; check "without values" 1 'ab' "WARNING: w\n$report"
run --print-values p.lisp; check "with values" 1 'a\n"a"\n(1 2)\nNIL\nERROR TYPE-ERROR\nb\n"b"\n' "WARNING: w\n$report"

# A report begins a line of its own, and a refusal keeps what was written before it.
printf '%s' "(princ \"e\" *error-output*) (car 5)" >p.lisp
run p.lisp; check "report after an open line" 1 '' 'e
p.lisp:1:33: error[type-error/argument]: argument 1 of CAR must be a list, got 5
  1 | (princ "e" *error-output*) (car 5)
    |                                 ^\n'
printf '%s' "(princ \"a\") (find-class 'x)" >r.lisp
run r.lisp; check "refusal" 3 'a' "r.lisp:1:13: refused: FIND-CLASS is not supported here
  1 | (princ \"a\") (find-class 'x)
    |             ^^^^^^^^^^^^^^^\n"
# So do the lines about a definition that failed, and the warnings at the end.
printf '%s\n' '(defun g () (if))' '(princ "x" *error-output*)' '(g)' '(defun h () (nowhere))' '(princ "y" *error-output*)' >g.lisp
run g.lisp; check "later errors and warnings" 1 '' 'g.lisp:1:13: error[program-error]: IF needs 2 or 3 arguments
  1 | (defun g () (if))
    |             ^^^^
  note: so G is not defined
xy
g.lisp: 1 later form failed only because G is not defined (see 1:13): line 3
g.lisp:4:14: warning[undefined-function]: there is no function NOWHERE
  4 | (defun h () (nowhere))
    |              ^^^^^^^\n'

usage='usage: arterial [--print-values] [--diagnostics OUT] FILE, or arterial --explain CODE\n'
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

# Output that cannot be written ends the program at once.
echo '(princ "a") (princ "b" *error-output*)' >w.lisp
none='arterial: the output cannot be written\n'
: >out; timeout 20 "$program" w.lisp >&- 2>err; code=$?; check "closed output" 2 '' "$none"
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
echo "(car 5) (princ 1) (find-class 'x)" >c.lisp
: >err; timeout 20 "$program" c.lisp >out 2>&-; code=$?; check "closed error output" 3 '1' ''

# Longer than one write, with characters of one to four bytes across its end.
echo '(defun f (n) (let ((l nil)) (dotimes (i n) (setq l (cons "aé€𝄞" l))) (format t "~{~A~}" l))) (princ (with-output-to-string (*standard-output*) (f 30001)))' >l.lisp
run l.lisp; for ((i = 0; i < 30001; i++)); do printf 'aé€𝄞'; done >want.out
count=$((count + 1)); cmp want.out out || { bad=$((bad + 1)); echo "FAIL a long text"; }
echo "output: $count checks, $bad wrong"
[ $bad = 0 ]
