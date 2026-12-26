#!/usr/bin/env bash
# Checks spec/classes.tsv: that each class exists, belongs to the class it says, and is below just those that its page lists. Usage: tests/classes.sh. Needs no SBCL.
# RUN is the program under test, ./arterial by default. FAILED=FILE saves the program there if it fails.
set -u
cd "$(dirname "$0")/.."
RUN=${RUN:-./arterial}
command -v "$RUN" >/dev/null || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
awk -F'\t' '!/^#/ && $1 != "name" { print $1 }' spec/classes.tsv >"$tmp/names"
{
  echo "(defvar *all* '($(tr '\n' ' ' <"$tmp/names")))"
  # The class of a condition type has a name of our own, which no program can write.
  cat <<'LISP'
(defun kind (c) (let ((k (class-of c))) (if (eq (class-of k) (find-class 'standard-class)) (string-left-trim "%" (string-upcase (symbol-name (class-name k)))) "?")))
(defun above (c) (remove-if-not (lambda (n) (subtypep c (find-class n))) *all*))
(dolist (n *all*)
  (let ((c (find-class n)))
    (unless (and (eq c (find-class n)) (eq (class-name c) n) (typep c 'class) (not (typep c 'structure-object))) (format t "~A is wrong~%" n))
    (format t "~A ~A~{ ~A~}~%" n (kind c) (above c))))
LISP
} >"$tmp/p.lisp"
timeout 60 "$RUN" "$tmp/p.lisp" >"$tmp/got" 2>"$tmp/errors"; code=$?
# The order within a list is checked where methods are chosen; here each is sorted.
sorted() { awk '{ n = split($0, w, " "); for (i = 4; i <= n; i++) for (j = i; j > 3 && w[j] < w[j-1]; j--) { t = w[j]; w[j] = w[j-1]; w[j-1] = t } s = w[1]; for (i = 2; i <= n; i++) s = s " " w[i]; print s }'; }
awk -F'\t' '!/^#/ && $1 != "name" { print $1, $2, $3 }' spec/classes.tsv | sorted >"$tmp/want"
sorted <"$tmp/got" >"$tmp/sorted"
count=$(wc -l <"$tmp/want")
if [ $code = 0 ] && [ "$count" -gt 70 ] && diff "$tmp/want" "$tmp/sorted"; then echo "classes: $count as their pages say"; exit 0; fi
[ -z "${FAILED:-}" ] || cp "$tmp/p.lisp" "$FAILED"
cat "$tmp/errors"; echo "classes: wrong, exit $code"; exit 1
