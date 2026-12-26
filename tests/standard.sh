#!/usr/bin/env bash
# Checks tests/standard.cases, whose answers come from the language definition. Needs no SBCL.
# Usage: tests/standard.sh. FAILED=FILE saves the first failing program there. An open finding, or a program marked `later`, that starts to pass is a failure too: remove its mark.
set -u
cd "$(dirname "$0")/.."
. tests/answer.sh
[ -x ./arterial ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
check() { # program, line with the mark and the expected answer; the first word written says how it went
  local program=$1 line=$2 p=$tmp/$BASHPID.lisp mark want got status
  mark=${line%%=> *} want=${line#*=> }
  printf '%s\n' "$program" >"$p"
  # In processor time, so that other work on the machine makes no difference. The clock only stops what waits for ever.
  got=$(ulimit -t 20; exec timeout 120 ./arterial --print-values "$p" 2>/dev/null </dev/null); status=$?
  judge $status "$got"; got=${got//$'\n'/ | }
  if [ "$got" = "$want" ]; then
    if [ -z "$mark" ]; then echo pass; return; fi
    echo "bad FIXED ${mark% }: remove its mark: $program"
  elif [ "$mark" = 'later ' ] && [ "$got" = refused ]; then echo later; return
  elif [ -n "$mark" ] && [ "$mark" != 'later ' ]; then echo open; return
  else printf 'bad FAIL %s\n  want %s\n  got  %s\n' "$program" "$want" "$got"; fi
  [ -z "${FAILED:-}" ] || [ -e "$FAILED" ] || cp "$p" "$FAILED"
}
program=() answer=() last=
while IFS= read -r line; do
  case $line in
    ''|'#'*) ;;
    '=> '*|F[0-9]*' => '*|'later => '*) program+=("$last") answer+=("$line") ;;
    *) last=$line ;;
  esac
done <tests/standard.cases
all=${#program[@]} jobs=8
for ((j = 0; j < jobs; j++)); do
  for ((i = j; i < all; i += jobs)); do check "${program[i]}" "${answer[i]}"; done >"$tmp/result.$j" &
done; wait
cat "$tmp"/result.* >"$tmp/results"
count() { grep -c "^$1" "$tmp/results"; }
pass=$(count 'pass$') open=$(count 'open$') later=$(count 'later$') bad=$(count 'bad ')
sed -n 's/^bad //p; /^  /p' "$tmp/results"
[ $((pass + open + later + bad)) = "$all" ] || { echo "FAIL: $all cases, but only $((pass + open + later + bad)) answers"; bad=$((bad + 1)); }
echo "standard: $pass pass, $open open findings, $later refused for now, $bad unexpected"
[ "$bad" = 0 ] && [ "$pass" -gt 0 ]
