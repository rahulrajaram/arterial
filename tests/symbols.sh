#!/usr/bin/env bash
# Checks that spec/symbols.tsv says what arterial really does with every standard symbol. Needs no SBCL.
#   supported, partial: the `works` program gives its result; a `lacks` program is refused.
#   refused: calling it, or reading or binding it as a variable, is refused. Types, declarations and
#     restarts are not checked yet: nothing that would use one is supported.
#   every name: a program may not redefine the name, or make it a special variable or a constant (CLHS 11.1.2.1.2).
#   every name, by name: BOUNDP, SYMBOL-VALUE, SET, MAKUNBOUND and PROGV refuse a variable that arterial lacks,
#     also with a handler around them; a name that is no variable has no value.
# Usage: tests/symbols.sh [-v]; -v lists every failure. FAILED=FILE saves the first failing program there.
# EVERY=N asks the questions about every name only for each Nth name.
set -u
cd "$(dirname "$0")/.."
. tests/answer.sh
[ -x ./arterial ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
# Names an open finding covers. When a count reaches zero, delete the entry; the check then stays strict.
declare -A open=()
ulimit -t 10 # for each program; a `timeout` in front of every one of the 6000 would double the time
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
export tmp

ask() { # role, name, program, expected: writes one line to $tmp/fail if arterial disagrees
  local f=$tmp/$BASHPID.lisp got status
  printf '%s\n' "$3" >"$f"
  got=$(timeout 10 ./arterial --print-values "$f" 2>/dev/null); status=$?
  judge $status "$got"; got=${got//$'\n'/ | }
  echo "$1" >>"$tmp/asked"
  [ "$got" = "$4" ] || printf '%s\t%s\t%s\twant %s\tgot %s\n' "$1" "$2" "$3" "$4" "$got" >>"$tmp/fail"
}
check() { # one table row
  local name role section status works lacks
  IFS=$'\x1f' read -r name role section status works lacks <<<"${1//$'\t'/$'\x1f'}"
  case $status in
    supported|partial)
      # A program that doesn't use the name shows nothing about it. FUNCTION and QUOTE are written #' and '.
      case ${works^^} in *"$name"*) ;; *) case $name in FUNCTION|QUOTE) ;; *) echo "the program for $name does not use it" >>"$tmp/bad" ;; esac ;; esac
      if [ -n "$works" ]; then ask works "$name" "${works% => *}" "${works##* => }"; else ask works "$name" "" "no works program"; fi
      if [ -n "$lacks" ]; then ask lacks "$name" "$lacks" refused; elif [ "$status" = partial ]; then ask lacks "$name" "" "no lacks program"; fi ;;
    refused)
      case $role in
        special-operator|macro|local-macro|function|local-function|generic-function|accessor)
          ask operator "$name" "($name)" refused; ask operator "$name" "($name 1 1)" refused ;;
        variable|constant)
          ask variable "$name" "$name" refused; ask variable "$name" "(let (($name 1)) $name)" refused ;;
      esac ;;
    *) echo "unknown status '$status' for $name" >>"$tmp/bad" ;;
  esac
}
redefine() {
  ask redefine "$1" "(defun $1 () 1)" "ERROR PROGRAM-ERROR"
  case $1 in NIL|T) return ;; esac # `(defconstant t 1)` is no form that shows more than the others
  if grep -qxF -- "$1" "$tmp/constants"; then # one that arterial has: no Lisp may change it
    ask redefine "$1" "(defvar $1)" "ERROR PROGRAM-ERROR"
    ask redefine "$1" "(defconstant $1 'a)" "ERROR SIMPLE-ERROR"
    return
  fi
  local want=refused; case $1 in "&"*) want="ERROR PROGRAM-ERROR" ;; esac # no variable can have the name of a lambda list keyword
  ask redefine "$1" "(defvar $1)" "$want"
  ask redefine "$1" "(defconstant $1 1)" "$want"
}
by_name() { # a variable that arterial lacks
  local form
  for form in "(boundp '$1)" "(symbol-value '$1)" "(set '$1 1)" "(makunbound '$1)" "(progv '($1) '(1) 1)" "(progv '($1) nil 1)"; do
    ask by-name "$1" "(ignore-errors $form)" refused
  done
  ask by-name "$1" "(funcall #'boundp '$1)" refused
}
no_values() { # names of no variable. None may be refused, so one program can ask about many; it answers with the names that are wrong
  ask by-name "$1..." "(let ((wrong nil)) (dolist (s '($*) wrong) (if (or (boundp s) (not (eq (handler-case (symbol-value s) (unbound-variable () 'none)) 'none))) (push s wrong))))" NIL
}
export -f ask check redefine by_name no_values
: >"$tmp/fail"; : >"$tmp/bad"
grep -v '^#' spec/symbols.tsv | tail -n +2 >"$tmp/rows"
awk -F '\t' '$2 == "constant" && $4 != "refused" { print $1 }' "$tmp/rows" >"$tmp/constants"
split -n l/8 "$tmp/rows" "$tmp/part."
for p in "$tmp"/part.*; do while IFS= read -r row; do check "$row"; done <"$p" & done; wait
cut -f1 "$tmp/rows" | sort -u >"$tmp/names"; awk -v n="${EVERY:-1}" 'NR % n == 0' "$tmp/names" >"$tmp/some"; split -n l/8 "$tmp/some" "$tmp/name."
for p in "$tmp"/name.*; do while IFS= read -r name; do redefine "$name"; done <"$p" & done; wait
awk -F '\t' '$2 == "variable" || $2 == "constant" { v[$1] = 1; if ($4 == "refused") r[$1] = 1 } { n[$1] = 1 }
  END { for (s in n) if (s != "NIL" && s != "T") print s, (s in r) ? "lacks" : (s in v) ? "has" : "no" }' "$tmp/rows" | sort >"$tmp/variables"
sed -n 's/ lacks$//p' "$tmp/variables" | awk -v n="${EVERY:-1}" 'NR % n == 0' >"$tmp/lacks"; split -n l/8 "$tmp/lacks" "$tmp/variable."
for p in "$tmp"/variable.*; do while read -r name; do by_name "$name"; done <"$p" & done; wait
sed -n 's/ no$//p' "$tmp/variables" | xargs -n 100 bash -c 'no_values "$@"' -

bad=$(wc -l <"$tmp/bad"); cat "$tmp/bad"
names=$(wc -l <"$tmp/names")
[ "$names" = 978 ] || { echo "FAIL: $names distinct names, expected 978"; bad=$((bad + 1)); }
for role in works lacks operator variable redefine by-name; do
  asked=$(grep -cx "$role" "$tmp/asked"); wrong=$(cut -f1 "$tmp/fail" | grep -cx "$role")
  finding=${open[$role]:-}
  printf '%-9s %4d checks, %4d wrong%s\n' "$role" "$asked" "$wrong" "${finding:+ (open finding $finding)}"
  if [ "$asked" = 0 ] && { { [ "$role" != variable ] && [ "$role" != operator ]; } ||
    { [ "$role" = variable ] && awk -F '\t' '$4 == "refused" && ($2 == "variable" || $2 == "constant") { found = 1 } END { exit !found }' "$tmp/rows"; } ||
    { [ "$role" = operator ] && awk -F '\t' '$4 == "refused" && ($2 == "special-operator" || $2 == "macro" || $2 == "local-macro" || $2 == "function" || $2 == "local-function" || $2 == "generic-function" || $2 == "accessor") { found = 1 } END { exit !found }' "$tmp/rows"; }; }; then echo "FAIL: nothing checked for $role"; bad=$((bad + 1)); fi
  if [ -n "$finding" ] && [ "$wrong" = 0 ]; then echo "FIXED $finding: delete its entry in this script"; bad=$((bad + 1)); fi
  if [ -z "$finding" ] && [ "$wrong" -gt 0 ]; then grep "^$role"$'\t' "$tmp/fail" | head -5
    [ -z "${FAILED:-}" ] || [ -e "$FAILED" ] || grep -m1 "^$role"$'\t' "$tmp/fail" | cut -f3 >"$FAILED"
    bad=$((bad + wrong)); fi
done
# The test of forms that move while they are read has every operator but those that evaluate no form.
sed -n '/^const EVERY_PART/,/^"#/p' src/collector_tests.blood >"$tmp/moved"
while read -r name; do
  case $name in declaim|defpackage|function|in-package|quote) continue ;; esac
  grep -qF -- "($name " "$tmp/moved" || { echo "FAIL: EVERY_PART in src/collector_tests.blood lacks $name"; bad=$((bad + 1)); }
done < <(awk -F '\t' '($2 == "macro" || $2 == "special-operator") && $4 != "refused" { print tolower($1) }' "$tmp/rows")
[ "${1:-}" = -v ] && sort "$tmp/fail"
awk -F '\t' '{ if (!($1 in s)) s[$1] = $4; else if (s[$1] != $4) s[$1] = "partial"; r[$4]++ }
  END { for (n in s) c[s[n]]++
        printf "symbols: %d supported, %d partial, %d refused, of %d\n", c["supported"], c["partial"], c["refused"], length(s)
        printf "roles:   %d supported, %d partial, %d refused, of %d\n", r["supported"], r["partial"], r["refused"], NR }' "$tmp/rows"
[ "$bad" = 0 ]
