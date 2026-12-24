#!/usr/bin/env bash
# Checks spec/values.tsv: each form around 0, 1, 2 and 19 values. Usage: tests/values.sh. Needs no SBCL.
# A form marked `refused` may only refuse; one that starts to work is a failure too, until its row says `supported`.
# RUN is the program under test, ./arterial by default.
set -u
cd "$(dirname "$0")/.."
RUN=${RUN:-./arterial}
command -v "$RUN" >/dev/null || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
vars='a b c d e f g h i j k l m n o p q r s u'
ok=0 refused=0 wrong=0
while IFS=$'\t' read -r form passes _ status; do
  case $form in ''|'#'*) continue ;; esac
  for count in 0 1 2 19; do
    given=$(seq -s ' ' 1 $count) want=()
    case $passes in all) kept=$count ;; one) kept=$((count < 1 ? count : 1)) ;; none) kept=0 ;; *) echo "bad row: $form"; exit 2 ;; esac
    for ((v = 1; v <= 20; v++)); do if ((v <= kept)); then want+=("$v"); else want+=(NIL); fi; done
    printf '(multiple-value-bind (%s) %s (list %s))\n' "$vars" "${form//_/(values${given:+ $given})}" "$vars" >"$tmp/p.lisp"
    got=$(timeout 20 "$RUN" "$tmp/p.lisp" 2>/dev/null); code=$?
    [ $code = 3 ] && got=refused
    if [ "$status" = refused ] && [ "$got" = refused ]; then refused=$((refused + 1))
    elif [ "$status" = supported ] && [ $code = 0 ] && [ "$got" = "(${want[*]})" ]; then ok=$((ok + 1))
    else wrong=$((wrong + 1)); printf 'WRONG %s with %s values, marked %s\n  want (%s)\n  got  %s, exit %s\n' "$form" $count "$status" "${want[*]}" "$got" $code; fi
  done
done <spec/values.tsv
echo "values: $ok right, $refused refused for now, $wrong wrong"
[ $wrong = 0 ] && [ $((ok + refused)) -gt 0 ]
