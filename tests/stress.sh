#!/usr/bin/env bash
# Runs the other checks with a collector that runs at every allocation and checks itself each time.
# Usage: tests/stress.sh PROGRAM, after: blood build arterial_stress.main -o PROGRAM
# SBCL is needed for compare.sh and grammar.sh. Without it they are skipped, and this exits 77 unless something failed.
set -u
program=$(realpath "${1:?usage: tests/stress.sh PROGRAM}")
cd "$(dirname "$0")/.."
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
# The checks run ./arterial from the directory above their own, so give them one with this program in it.
ln -s "$PWD/tests" "$PWD/spec" "$PWD/src" "$tmp/"
ln -s "$program" "$tmp/arterial"
echo '(defun f (l) (tagbody again (setq l (cons 1 l)) (go again))) (f nil) (list 1 2)' >"$tmp/full.lisp"
[ "$("$tmp/arterial" --print-values "$tmp/full.lisp")" = $'F\nERROR HEAP-EXHAUSTED\n(1 2)' ] || { echo "FAIL: a full heap"; exit 1; }
status=0
run() { "$tmp/tests/$1" "${@:2}" >"$tmp/$1.log" 2>&1; echo $? >"$tmp/$1.status"; }
run symbols.sh & run standard.sh & run values.sh & run compare.sh 16 200 & run grammar.sh 300 & run function-values.sh 300 & run reports.py & wait
for check in symbols.sh standard.sh values.sh compare.sh grammar.sh function-values.sh reports.py; do
  case $(cat "$tmp/$check.status") in
    0) echo "ok   $check: $(tail -1 "$tmp/$check.log")" ;;
    77) echo "SKIP $check: $(tail -1 "$tmp/$check.log")"; [ $status != 0 ] || status=77 ;;
    *) echo "FAIL $check"; grep -v '^ok' "$tmp/$check.log" | head -20; status=1 ;;
  esac
done
exit $status
