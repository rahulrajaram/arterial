#!/usr/bin/env bash
# Checks that spec/symbols.tsv says what arterial really does with every standard symbol. Needs no SBCL.
#   supported, partial: the `works` program gives its result; a `lacks` program is refused.
#   refused: calling it, or reading or binding it as a variable, is refused. Types, declarations and
#     restarts are not checked yet: nothing that would use one is supported.
#   every name: a program may not redefine the name, or make it a special variable or a constant (CLHS 11.1.2.1.2).
#   every name, by name: BOUNDP, SYMBOL-VALUE, SET, MAKUNBOUND and PROGV refuse a variable that arterial lacks,
#     also with a handler around them; a name that is no variable has no value.
# Usage: tests/symbols.sh [-v]; -v lists every failure. FAILED=FILE saves the first failing program there.
set -u
cd "$(dirname "$0")/.."
[ -x ./arterial ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
# Names an open finding covers. When a count reaches zero, delete the entry; the check then stays strict.
declare -A open=()
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
export tmp

ask() { # role, name, program, expected: writes one line to $tmp/fail if arterial disagrees
  local f=$tmp/$BASHPID.lisp got status
  printf '%s\n' "$3" >"$f"
  got=$(timeout 10 ./arterial "$f" 2>/dev/null); status=$?
  case $status in 0) got=${got//$'\n'/ | } ;; 3) got=refused ;; *) got="crash or timeout, status $status" ;; esac
  echo "$1" >>"$tmp/asked"
  [ "$got" = "$4" ] || printf '%s\t%s\t%s\twant %s\tgot %s\n' "$1" "$2" "$3" "$4" "$got" >>"$tmp/fail"
}
check() { # one table row
  local name role section status works lacks
  IFS=$'\x1f' read -r name role section status works lacks <<<"${1//$'\t'/$'\x1f'}"
  case $status in
    supported|partial)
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
  ask redefine "$1" "(defun $1 () 1)" refused
  case $1 in NIL|T) return ;; esac # constants that arterial has: DEFVAR and DEFCONSTANT do not change them
  ask redefine "$1" "(defvar $1)" refused
  ask redefine "$1" "(defconstant $1 1)" refused
}
by_name() { # name, whether the standard defines a variable by it, whether arterial lacks that one
  local form
  case $1 in NIL|T) return ;; esac
  if [ "$3" = lacks ]; then
    for form in "(boundp '$1)" "(symbol-value '$1)" "(set '$1 1)" "(makunbound '$1)" "(progv '($1) '(1) 1)" "(progv '($1) nil 1)"; do
      ask by-name "$1" "(ignore-errors $form)" refused
    done
    ask by-name "$1" "(funcall #'boundp '$1)" refused
  elif [ "$2" = no ]; then
    ask by-name "$1" "(list (boundp '$1) (handler-case (symbol-value '$1) (unbound-variable () 'none)))" "(NIL NONE)"
  fi
}
export -f ask check redefine by_name
: >"$tmp/fail"; : >"$tmp/bad"
grep -v '^#' spec/symbols.tsv | tail -n +2 >"$tmp/rows"
split -n l/8 "$tmp/rows" "$tmp/part."
for p in "$tmp"/part.*; do while IFS= read -r row; do check "$row"; done <"$p" & done; wait
cut -f1 "$tmp/rows" | sort -u >"$tmp/names"; split -n l/8 "$tmp/names" "$tmp/name."
for p in "$tmp"/name.*; do while IFS= read -r name; do redefine "$name"; done <"$p" & done; wait
awk -F '\t' '$2 == "variable" || $2 == "constant" { v[$1] = 1; if ($4 == "refused") r[$1] = 1 } { n[$1] = 1 }
  END { for (s in n) print s, (s in v) ? "variable" : "no", (s in r) ? "lacks" : "-" }' "$tmp/rows" >"$tmp/variables"
split -n l/8 "$tmp/variables" "$tmp/variable."
for p in "$tmp"/variable.*; do while read -r name is lacks; do by_name "$name" "$is" "$lacks"; done <"$p" & done; wait

bad=$(wc -l <"$tmp/bad"); cat "$tmp/bad"
names=$(wc -l <"$tmp/names")
[ "$names" = 978 ] || { echo "FAIL: $names distinct names, expected 978"; bad=$((bad + 1)); }
for role in works lacks operator variable redefine by-name; do
  asked=$(grep -cx "$role" "$tmp/asked"); wrong=$(cut -f1 "$tmp/fail" | grep -cx "$role")
  finding=${open[$role]:-}
  printf '%-9s %4d checks, %4d wrong%s\n' "$role" "$asked" "$wrong" "${finding:+ (open finding $finding)}"
  if [ "$asked" = 0 ]; then echo "FAIL: nothing checked for $role"; bad=$((bad + 1)); fi
  if [ -n "$finding" ] && [ "$wrong" = 0 ]; then echo "FIXED $finding: delete its entry in this script"; bad=$((bad + 1)); fi
  if [ -z "$finding" ] && [ "$wrong" -gt 0 ]; then grep "^$role"$'\t' "$tmp/fail" | head -5
    [ -z "${FAILED:-}" ] || [ -e "$FAILED" ] || grep -m1 "^$role"$'\t' "$tmp/fail" | cut -f3 >"$FAILED"
    bad=$((bad + wrong)); fi
done
[ "${1:-}" = -v ] && sort "$tmp/fail"
awk -F '\t' '{ if (!($1 in s)) s[$1] = $4; else if (s[$1] != $4) s[$1] = "partial"; r[$4]++ }
  END { for (n in s) c[s[n]]++
        printf "symbols: %d supported, %d partial, %d refused, of %d\n", c["supported"], c["partial"], c["refused"], length(s)
        printf "roles:   %d supported, %d partial, %d refused, of %d\n", r["supported"], r["partial"], r["refused"], NR }' "$tmp/rows"
[ "$bad" = 0 ]
