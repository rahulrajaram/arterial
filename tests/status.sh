#!/usr/bin/env bash
# Checks the exit status of whole programs.
cd "$(dirname "$0")/.." || exit 2
[ -x ./arterial ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -r "$tmp"' EXIT
bad=0 runs=0
check() { # status, output, program
  printf '%s' "$3" >"$tmp/p.lisp"
  local got status
  runs=$((runs + 1))
  got=$(timeout 10 ./arterial --print-values "$tmp/p.lisp" 2>/dev/null); status=$?
  [ "$status" = "$1" ] && [ "${got//$'\n'/ | }" = "$2" ] && return
  echo "FAIL $3"; echo "  want status $1: $2"; echo "  got  status $status: ${got//$'\n'/ | }"; bad=1
}
check 0 "" ""
check 0 "1 | 2" "1 2"
check 0 "ERROR" "'error"
check 1 "ERROR TYPE-ERROR | 2" "(car 1) 2"
check 1 "1 | ERROR UNDEFINED-FUNCTION NO-SUCH" "1 (no-such)"
check 1 "ERROR TYPE-ERROR | ERROR UNBOUND-VARIABLE X | 3" "(car 1) x 3"
check 3 "1" "1 (method-combination-error \"x\") 2"
check 3 "ERROR TYPE-ERROR" "(car 1) (method-combination-error \"x\") 2"
check 1 "ERROR TYPE-ERROR | ERROR END-OF-FILE" "(car 1) (list 1"
check 1 "1 | ERROR READER-ERROR" "1 ) 2"
check 1 "ERROR READER-ERROR" "(no-package:f) 2"
check 0 '1 | (#P"a") | 2' '1 (list #p"a") 2'
check 3 "1" '1 (list #p"a*") 2'
# A refusal where handlers wait says why none of them saw it.
printf '(handler-case (method-combination-error "x") (error () 1))' >"$tmp/p.lisp"
timeout 10 ./arterial "$tmp/p.lisp" 2>&1 | grep -q 'note: arterial stopped on purpose' || { echo "FAIL a refusal inside HANDLER-CASE has no note"; bad=1; }
runs=$((runs + 1)); timeout 10 ./arterial "$tmp/none.lisp" 2>/dev/null; [ $? = 2 ] || { echo "FAIL a missing file: want status 2"; bad=1; }
# The file of diagnostics must not take the place of the program, by whatever name.
printf '(car 1)' >"$tmp/p.lisp"; ln -s p.lisp "$tmp/link"; ln "$tmp/p.lisp" "$tmp/other"
for out in p.lisp ./p.lisp link other; do
  runs=$((runs + 1)); timeout 10 ./arterial --diagnostics "$tmp/$out" "$tmp/p.lisp" >/dev/null 2>&1
  [ $? = 2 ] && [ "$(<"$tmp/p.lisp")" = "(car 1)" ] || { echo "FAIL the diagnostics overwrite the program as $out"; bad=1; }
done
[ $bad = 0 ] && echo "ok: exit status of $runs runs, and the note of a refusal"
exit $bad
