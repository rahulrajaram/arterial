#!/usr/bin/env bash
# Checks tests/standard.cases, whose answers come from the language definition. Needs no SBCL.
# Usage: tests/standard.sh. An open finding, or a program marked `later`, that starts to pass is a failure too: remove its mark.
set -u
cd "$(dirname "$0")/.."
[ -x ./arterial ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
pass=0 open=0 later=0 bad=0 program=
while IFS= read -r line; do
  case $line in
    ''|'#'*) continue ;;
    '=> '*|F[0-9]*' => '*|'later => '*) ;;
    *) program=$line; continue ;;
  esac
  mark=${line%%=> *} want=${line#*=> }
  printf '%s\n' "$program" >"$tmp/p.lisp"
  got=$(timeout 10 ./arterial "$tmp/p.lisp" 2>/dev/null); status=$?
  case $status in 0) got=${got//$'\n'/ | } ;; 3) got=refused ;; *) got="crash or timeout, status $status" ;; esac
  if [ "$got" = "$want" ]; then
    if [ -z "$mark" ]; then pass=$((pass + 1)); else bad=$((bad + 1)); echo "FIXED ${mark% }: remove its mark: $program"; fi
  elif [ "$mark" = 'later ' ] && [ "$got" = refused ]; then later=$((later + 1))
  elif [ -n "$mark" ] && [ "$mark" != 'later ' ]; then open=$((open + 1))
  else bad=$((bad + 1)); printf 'FAIL %s\n  want %s\n  got  %s\n' "$program" "$want" "$got"; fi
done <tests/standard.cases
echo "standard: $pass pass, $open open findings, $later refused for now, $bad unexpected"
[ "$bad" = 0 ] && [ "$pass" -gt 0 ]
