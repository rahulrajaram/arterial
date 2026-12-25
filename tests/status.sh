#!/usr/bin/env bash
# Checks the exit status of whole programs.
cd "$(dirname "$0")/.." || exit 2
[ -x ./arterial ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -r "$tmp"' EXIT
bad=0
check() { # status, output, program
  printf '%s' "$3" >"$tmp/p.lisp"
  local got status
  got=$(timeout 10 ./arterial "$tmp/p.lisp" 2>/dev/null); status=$?
  [ "$status" = "$1" ] && [ "${got//$'\n'/ | }" = "$2" ] && return
  echo "FAIL $3"; echo "  want status $1: $2"; echo "  got  status $status: ${got//$'\n'/ | }"; bad=1
}
check 0 "" ""
check 0 "1 | 2" "1 2"
check 0 "ERROR" "'error"
check 1 "ERROR TYPE-ERROR | 2" "(car 1) 2"
check 1 "1 | ERROR UNDEFINED-FUNCTION NO-SUCH" "1 (no-such)"
check 1 "ERROR TYPE-ERROR | ERROR UNBOUND-VARIABLE X | 3" "(car 1) x 3"
check 3 "1" "1 (open 1) 2"
check 3 "ERROR TYPE-ERROR" "(car 1) (open 1) 2"
check 3 "ERROR TYPE-ERROR" "(car 1) (list 1"
timeout 10 ./arterial "$tmp/none.lisp" 2>/dev/null; [ $? = 2 ] || { echo "FAIL a missing file: want status 2"; bad=1; }
[ $bad = 0 ] && echo "ok: exit status of 10 runs"
exit $bad
