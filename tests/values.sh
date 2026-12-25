#!/usr/bin/env bash
# Checks spec/values.tsv: each form around 0, 1, 2 and 19 values. Usage: tests/values.sh. Needs no SBCL.
# A form marked `refused` may only refuse; one that starts to work is a failure too, until its row says `supported`.
# RUN is the program under test, ./arterial by default. FAILED=FILE saves the first failing program there.
set -u
cd "$(dirname "$0")/.."
RUN=${RUN:-./arterial}
command -v "$RUN" >/dev/null || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
vars='a b c d e f g h i j k l m n o p q r s u'
check() { # one row of the table
  local form=$1 passes=$2 status=$3 p=$tmp/$BASHPID.lisp count given want kept v got code
  for count in 0 1 2 19; do
    given=$(seq -s ' ' 1 $count) want=()
    case $passes in all) kept=$count ;; one) kept=$((count < 1 ? count : 1)) ;; none) kept=0 ;; *) echo "WRONG row: $form"; return ;; esac
    for ((v = 1; v <= 20; v++)); do if ((v <= kept)); then want+=("$v"); else want+=(NIL); fi; done
    printf '(multiple-value-bind (%s) %s (list %s))\n' "$vars" "${form//_/(values${given:+ $given})}" "$vars" >"$p"
    got=$(timeout 20 "$RUN" --print-values "$p" 2>/dev/null); code=$?
    [ $code = 3 ] && got=refused
    if [ "$status" = refused ] && [ "$got" = refused ]; then echo refused
    elif [ "$status" = supported ] && [ $code = 0 ] && [ "$got" = "(${want[*]})" ]; then echo ok
    else [ -z "${FAILED:-}" ] || [ -e "$FAILED" ] || cp "$p" "$FAILED"; printf 'WRONG %s with %s values, marked %s\n  want (%s)\n  got  %s, exit %s\n' "$form" $count "$status" "${want[*]}" "$got" $code; fi
  done
}
rows=()
while IFS=$'\t' read -r form passes _ status; do
  case $form in ''|'#'*) ;; *) rows+=("$form" "$passes" "$status") ;; esac
done <spec/values.tsv
jobs=8
for ((j = 0; j < jobs; j++)); do
  for ((i = 3 * j; i < ${#rows[@]}; i += 3 * jobs)); do check "${rows[@]:i:3}"; done >"$tmp/result.$j" &
done; wait
cat "$tmp"/result.* >"$tmp/results"
ok=$(grep -c '^ok$' "$tmp/results") refused=$(grep -c '^refused$' "$tmp/results") wrong=$(grep -c '^WRONG' "$tmp/results")
grep -v '^ok$\|^refused$' "$tmp/results"
all=$((${#rows[@]} / 3 * 4))
[ $((ok + refused + wrong)) = $all ] || { echo "WRONG: $all programs, but only $((ok + refused + wrong)) answers"; wrong=$((wrong + 1)); }
echo "values: $ok right, $refused refused for now, $wrong wrong"
[ $wrong = 0 ] && [ $((ok + refused)) -gt 0 ]
