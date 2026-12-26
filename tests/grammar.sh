#!/usr/bin/env bash
# Checks arterial against the grammars in spec/: syntax, mutations and the results of generated programs.
# Usage: tests/grammar.sh [COUNT] [SEED]. Needs SBCL to run the generator, but not for any answer. Exits 77 without it.
# ARTERIAL is the program under test, ./arterial by default. GRAMMAR_AS_SUPPORTED=1 checks only call, literal and
# program rows, and expects answers even where the grammar's entry still says `refused`.
# GRAMMAR_IN_EVAL=1 wraps each top-level form of call and program rows in EVAL.
# FAILED=FILE saves the first failing program there.
set -u
cd "$(dirname "$0")/.."
. tests/answer.sh
sbcl=${SBCL:-sbcl} count=${1:-1000}
if ! command -v "$sbcl" >/dev/null; then echo "SKIP: no SBCL found (set SBCL=/path/to/sbcl)"; exit 77; fi
export ARTERIAL=${ARTERIAL:-./arterial}
[ -x "$ARTERIAL" ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
"$sbcl" --script tests/grammar.lisp "$tmp" "${2:-1}" "$count" || { echo "FAIL: the generator stopped"; exit 1; }
check() {
  for want; do
    p=${want%.want}.lisp
    got=$(timeout 10 "$ARTERIAL" --print-values "$p" 2>"$p.said"); status=$?
    expected=$(<"$want")
    judge $status "$got"
    # A malformed form inside of the function is told of when the function is compiled, and is an error only when that gets there.
    if [ "$got" = F ] && grep -q ': warning\[\(program-error\|condition\)' "$p.said"; then got="ERROR PROGRAM-ERROR"; fi
    # A type of THE that isn't known: the function may be defined, and if the program calls it, the call has to be an error.
    case $expected/$got in
      "an error when called"/F$'\n'"ERROR "*|"an error when called"/refused|"defined or rejected"/F|"defined or rejected"/refused|"defined or rejected"/"ERROR PROGRAM-ERROR") echo ok; continue ;;
    esac
    # `rejected` stands for an error or a refusal.
    if [ "$expected" = rejected ] && [ "$got" = "ERROR PROGRAM-ERROR" ]; then
      echo ok; echo error
    elif [ "$got" = "$expected" ] || [ "$expected $got" = "rejected refused" ]; then
      echo ok
    else
      printf 'FAIL %s\n  want %s\n  got  %s (status %s)\n' "$(<"$p")" "$expected" "$got" "$status" >&2
      [ -z "${FAILED:-}" ] || [ -e "$FAILED" ] || cp "$p" "$FAILED"
    fi
  done
}
export -f check
find "$tmp" -name '*.want' -print0 |
  xargs -0 -P 16 -n 25 bash -c 'check "$@"' _ >"$tmp/results" 2>"$tmp/errors"
all=$(find "$tmp" -name '*.want' | wc -l) ok=$(grep -c '^ok$' "$tmp/results")
head -"${SHOW:-30}" "$tmp/errors"
either=$(find "$tmp" -name '*.want' -print0 | xargs -0 grep -lx rejected | wc -l) errors=$(grep -c '^error$' "$tmp/results")
echo "grammar: $ok of $all as the grammars say; $errors of $either forms that may be either are errors, the others refused"
minimum=$((count * 14 + 1))
if [ "${GRAMMAR_AS_SUPPORTED:-0}" = 1 ]; then minimum=$((count * 9)); fi
# Half of them were errors with the seeds tried. Far fewer would mean that arterial has stopped looking.
[ "$ok" = "$all" ] && [ "$all" -ge "$minimum" ] && [ $((errors * 3)) -ge "$either" ]
