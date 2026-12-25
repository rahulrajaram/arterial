#!/usr/bin/env bash
# Runs the ANSI Common Lisp test suite on arterial, each test in a process of its own.
# Usage: ANSI_TEST=/path/to/ansi-test tests/ansi.sh [RESULTS]. Writes one line per test to RESULTS.
# SBCL loads the suite and compares; it answers nothing. Exits 77 if the suite or SBCL is missing, 1 on a failure or crash.
set -u
cd "$(dirname "$0")/.."
sbcl=${SBCL:-sbcl}
if ! command -v "$sbcl" >/dev/null; then echo "SKIP: no SBCL found (set SBCL=/path/to/sbcl)"; exit 77; fi
if [ ! -f "${ANSI_TEST:-}/gclload1.lsp" ]; then echo "SKIP: no ANSI suite (set ANSI_TEST to a checkout of ansi-test)"; exit 77; fi
[ -x ./arterial ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
"$sbcl" --noinform --no-sysinit --no-userinit --disable-debugger --load tests/ansi.lisp --quit --end-toplevel-options \
  "$PWD" "$ANSI_TEST/" "$tmp" "$(realpath -m "${1:-$tmp/results}")" 2>"$tmp/err"
status=$?
# SBCL ends with 1 as well if the runner itself fails; the report leaves its results then unwritten.
if [ $status -gt 1 ] || [ ! -s "$tmp/done" ]; then tail -20 "$tmp/err"; exit 2; fi
exit $status
