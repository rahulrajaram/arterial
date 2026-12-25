#!/usr/bin/env bash
# Checks arterial against the grammars in spec/: tokens and lambda lists, valid and mutated, and macro characters.
# Usage: tests/grammar.sh [COUNT] [SEED]. Needs SBCL to run the generator, but not for any answer. Exits 77 without it.
# FAILED=FILE saves the first failing program there.
set -u
cd "$(dirname "$0")/.."
sbcl=${SBCL:-sbcl} count=${1:-1000}
if ! command -v "$sbcl" >/dev/null; then echo "SKIP: no SBCL found (set SBCL=/path/to/sbcl)"; exit 77; fi
[ -x ./arterial ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
"$sbcl" --script tests/grammar.lisp "$tmp" "${2:-1}" "$count" || { echo "FAIL: the generator stopped"; exit 1; }
check() {
  for want; do
    p=${want%.want}.lisp
    got=$(timeout 10 ./arterial "$p" 2>/dev/null); status=$?
    case $status in 0) ;; 3) got=refused ;; *) got="crash or timeout, status $status" ;; esac
    if [ "$got" = "$(cat "$want")" ]; then echo ok
    else printf 'FAIL %s\n  want %s\n  got  %s\n' "$(cat "$p")" "$(cat "$want")" "$got"
      [ -z "${FAILED:-}" ] || [ -e "$FAILED" ] || cp "$p" "$FAILED"; fi
  done
}
export -f check
find "$tmp" -name '*.want' -print0 | xargs -0 -P 8 -n 50 bash -c 'check "$@"' _ >"$tmp/results"
all=$(find "$tmp" -name '*.want' | wc -l) ok=$(grep -c '^ok$' "$tmp/results")
grep -v '^ok$' "$tmp/results" | head -"${SHOW:-30}"
echo "grammar: $ok of $all as the grammars say"
[ "$ok" = "$all" ] && [ "$all" -gt $((count * 3)) ]
