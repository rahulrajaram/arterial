#!/usr/bin/env bash
# Checks the commands of the command line (run, eval, check, explain, build, help) against the first forms, which must give what they gave before.
# Usage: tests/cli.sh. ARTERIAL is the program under test, ./arterial by default.
set -u
cd "$(dirname "$0")/.."
program=$(realpath "${ARTERIAL:-./arterial}")
[ -x "$program" ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
cd "$tmp" || exit 2
# No ready-made library from outside changes what is compared here.
export ARTERIAL_CACHE=off
bad=0 count=0
fail() { bad=$((bad + 1)); echo "FAIL $*"; }
# check NAME STATUS OUT ERR: what the last run gave, every newline compared.
check() {
  count=$((count + 1))
  printf '%b' "$3" >want.out; printf '%b' "$4" >want.err
  if [ $code != "$2" ] || ! cmp -s want.out out || ! cmp -s want.err err; then
    fail "$1: status $code, not $2"; diff want.out out | head -5; diff want.err err | head -5
  fi
}
run() { : >out; : >err; (ulimit -t 20; exec timeout 60 "$program" "$@") >out 2>err; code=$?; }
# same NAME ARGS... -- ARGS...: both command lines give the same status, output and errors.
same() {
  local name=$1; shift; local a=() b=(); while [ "$1" != -- ]; do a+=("$1"); shift; done; shift; b=("$@")
  count=$((count + 1))
  run "${a[@]}"; local c1=$code; mv out o1; mv err e1
  run "${b[@]}"
  if [ $c1 != $code ] || ! cmp -s o1 out || ! cmp -s e1 err; then fail "$name: ${a[*]} gave $c1, ${b[*]} gave $code"; diff o1 out | head -5; diff e1 err | head -5; fi
}

printf '%s' '(princ "a") (list 1 2) (car 5) (princ "b")' >p.lisp
same "run is the first form" p.lisp -- run p.lisp
same "run -p is --print-values" --print-values p.lisp -- run -p p.lisp
same "run with both long options" --print-values --diagnostics d1.json p.lisp -- run --print-values --diagnostics d2.json p.lisp
cmp -s d1.json d2.json || fail "the diagnostics of run and of the first form differ"
same "explain is --explain" --explain type-error -- explain type-error
same "an unknown code" --explain no-such-code -- explain no-such-code
run run p.lisp; [ $code = 1 ] || fail "a form in error: status $code"

# Standard input and the command line instead of a file.
run run - <p.lisp; check "standard input" 1 'ab' '<stdin>:1:29: error[type-error/argument]: argument 1 of CAR must be a list, got 5
  1 | (princ "a") (list 1 2) (car 5) (princ "b")
    |                             ^\n'
run eval -p '(+ 1 2) (string-upcase "x")'; check "eval with values" 0 '3\n"X"\n' ''
run eval '(princ (* 6 7))'; check "eval" 0 '42' ''
run -e '(princ 1)'; check "-e" 0 '1' ''
run --print-values -e '(car 5)'; check "-e with an error" 1 'ERROR TYPE-ERROR\n' '<eval>:1:6: error[type-error/argument]: argument 1 of CAR must be a list, got 5
  1 | (car 5)
    |      ^\n'
run eval '(method-combination-error 1)'; check "a refusal" 3 '' '<eval>:1:1: refused: METHOD-COMBINATION-ERROR is not supported here
  1 | (method-combination-error 1)
    | ^^^^^^^^^^^^^^^^^^^^^^^^^^^^\n'
run eval -d e.json '(car 5)'; [ $code = 1 ] && grep -q '"file":"<eval>"' e.json || fail "eval writes its diagnostics: status $code"
count=$((count + 1))
run eval -- '-1'; check "an expression that starts with -" 0 '' ''

# check reads and runs nothing but what changes the reading.
printf '%s\n' '(defpackage :tools (:use :cl))' '(in-package :tools)' '(defun f () (princ "ran"))' '(f)' '(tools::f)' >good.lisp
run check good.lisp; check "a program that reads" 0 '' ''
run good.lisp; check "the same program runs" 0 'ranran' ''
printf '%s\n' '(princ "x")' '(defun g (' >cut.lisp
run check cut.lisp; [ $code = 1 ] && [ ! -s out ] && grep -q 'cut.lisp:2:1' err || fail "check of an unfinished form: status $code"
printf '%s' '(princ "x") )' >extra.lisp
run check extra.lisp; [ $code = 1 ] && [ ! -s out ] || fail "check of an extra parenthesis: status $code"
run check - <good.lisp; check "check of standard input" 0 '' ''
run check -d c.json cut.lisp; [ $code = 1 ] && grep -q '"event":"diagnostic"' c.json || fail "check writes its diagnostics"
run check nothing.lisp; check "check of no file" 2 '' 'arterial: cannot read nothing.lisp\n'
run run nothing.lisp; check "run of no file" 2 '' 'arterial: cannot read nothing.lisp\n'

# Usage.
run help; [ $code = 0 ] && head -1 out | grep -q '^arterial: a Common Lisp compiler$' && [ ! -s err ] || fail "help: status $code"
cp out help.out
for h in --help -h; do run $h; [ $code = 0 ] && cmp -s out help.out || fail "$h"; done
usage() { printf '%s\n' "$1"; }
run run; check "run alone" 2 '' "$(usage 'usage: arterial run [-p|--print-values] [-d|--diagnostics OUT] FILE|-')\n"
run eval; check "eval alone" 2 '' "$(usage 'usage: arterial eval [-p|--print-values] [-d|--diagnostics OUT] EXPR')\n"
run check -p good.lisp; check "check with values" 2 '' "$(usage 'usage: arterial check [-d|--diagnostics OUT] FILE|-')\n"
run explain; check "explain alone" 2 '' 'usage: arterial explain CODE\n'
run run p.lisp extra; check "two files" 2 '' "$(usage 'usage: arterial run [-p|--print-values] [-d|--diagnostics OUT] FILE|-')\n"
run -x; check "the first usage line" 2 '' 'usage: arterial [--print-values] [--diagnostics OUT] FILE, or arterial --explain CODE, or arterial --precompile OUT\n'
# A file by the name of a command still runs.
printf '%s' '(princ "file")' >run
run run; check "a file named run" 0 'file' ''

# build -o writes what --precompile writes.
run build -o one; [ $code = 0 ] || fail "build -o: status $code"
run --precompile two; [ $code = 0 ] && cmp -s one two || fail "build -o and --precompile differ"

# build keeps the library apart, and runs of the same program use it with the same answers. Nothing else is written anywhere.
printf '%s' "(princ (butlast '(1 2 3))) (format t \"~{~A~^-~}\" '(a b)) (car 5)" >lib.lisp
cache() { env -u ARTERIAL_CACHE ARTERIAL_CACHE_DIR="$tmp/cache" "$@"; }
count=$((count + 1))
cache "$program" build >built 2>err; code=$?
[ $code = 0 ] && [ ! -s err ] && [ "$(dirname "$(cat built)")" = "$tmp/cache" ] && [ -s "$(cat built)" ] || fail "build: status $code, $(cat built err)"
run --print-values lib.lisp; mv out off.out; mv err off.err; c1=$code
count=$((count + 1))
: >out; : >err; cache "$program" --print-values lib.lisp >out 2>err; code=$?
[ $code = $c1 ] && cmp -s out off.out && cmp -s err off.err || fail "the library kept apart changes an answer: status $code"
count=$((count + 1))
cache "$program" build >again; cmp -s built again || fail "build again"
# A copy of the program has another stamp, so the hash says it is the same.
count=$((count + 1))
cp "$program" copy; : >out; : >err; cache ./copy --print-values lib.lisp >out 2>err; code=$?
[ $code = $c1 ] && cmp -s out off.out && cmp -s err off.err || fail "a copy of the program: status $code"
# A damaged one is passed over, never refused.
count=$((count + 1))
printf 'x' | dd of="$(cat built)" bs=1 seek=4000 conv=notrunc 2>/dev/null
: >out; : >err; cache "$program" --print-values lib.lisp >out 2>err; code=$?
[ $code = $c1 ] && cmp -s out off.out && cmp -s err off.err || fail "a damaged library kept apart: status $code"
count=$((count + 1))
truncate -s 100 "$(cat built)"; : >out; : >err; cache "$program" --print-values lib.lisp >out 2>err; code=$?
[ $code = $c1 ] && cmp -s out off.out || fail "a library kept apart cut short: status $code"
count=$((count + 1))
env ARTERIAL_CACHE=off "$program" build >out 2>err; code=$?
[ $code = 2 ] && [ ! -s out ] && grep -q 'no place for the ready-made library' err || fail "build without a place: status $code"
# A relative directory counts for nothing: the next one is taken.
count=$((count + 1))
env -u ARTERIAL_CACHE -u XDG_CACHE_HOME ARTERIAL_CACHE_DIR=relative HOME="$tmp/home" "$program" build >out 2>err; code=$?
[ $code = 0 ] && grep -q "^$tmp/home/.cache/arterial/ready-" out && [ ! -e relative ] || fail "a relative directory: status $code, $(cat out err)"
count=$((count + 1))
env -u ARTERIAL_CACHE -u ARTERIAL_CACHE_DIR XDG_CACHE_HOME="$tmp/xdg" "$program" build >out 2>err; code=$?
[ $code = 0 ] && grep -q "^$tmp/xdg/arterial/ready-" out || fail "XDG_CACHE_HOME: status $code"
count=$((count + 1))
cache ./one build >out 2>err; code=$?
[ $code = 0 ] && [ "$(cat out)" = "this program has its library ready-made inside" ] || fail "build of a ready program: status $code"
echo "cli: $count checks, $bad wrong"
[ $bad = 0 ]
