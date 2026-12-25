#!/usr/bin/env bash
# Compares arterial with SBCL on tests/programs and on random programs.
# Usage: tests/compare.sh [SEEDS] [FORMS_PER_SEED]; set SBCL to choose the reference. Exits 77 without one.
# FAILED=FILE saves the first failing program there.
set -u
cd "$(dirname "$0")/.."
. tests/answer.sh
sbcl=${SBCL:-sbcl}
if ! command -v "$sbcl" >/dev/null; then echo "SKIP: no SBCL found (set SBCL=/path/to/sbcl)"; exit 77; fi
[ -x ./arterial ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
export sbcl tmp

save() { [ -z "${FAILED:-}" ] || [ -e "$FAILED" ] || cp "$1" "$FAILED"; }
one() { # name, program
  local got status
  timeout 20 ./arterial --print-values "$2" >"$tmp/$1.got" 2>"$tmp/$1.err"; status=$?
  judge $status "$(<"$tmp/$1.got")"
  [ "$got" = "$(<"$tmp/$1.got")" ] || { echo "FAIL $1: ${got:0:200} $(cat "$tmp/$1.err")"; save "$2"; return 1; }
  timeout 60 "$sbcl" --noinform --no-sysinit --no-userinit --disable-debugger --load tests/reference.lisp --quit \
    --end-toplevel-options "$2" >"$tmp/$1.want" 2>/dev/null
  if diff "$tmp/$1.got" "$tmp/$1.want" >"$tmp/$1.diff"; then echo "ok   $1 ($(wc -l <"$tmp/$1.got") forms)"
  else echo "FAIL $1"; head -8 "$tmp/$1.diff"; save "$2"; return 1; fi
}
fuzz() { "$sbcl" --script tests/fuzz.lisp "$1" "$2" >"$tmp/seed$1.lisp" && one "seed$1" "$tmp/seed$1.lisp"; }
export -f one fuzz save

{ for p in tests/programs/*.lisp; do echo "one $(basename "$p" .lisp) $p"; done
  for s in $(seq 1 "${1:-8}"); do echo "fuzz $s ${2:-300}"; done
} | xargs -P 8 -I{} bash -c '{}'
