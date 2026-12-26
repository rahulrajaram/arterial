#!/usr/bin/env bash
# Runs the ANSI Common Lisp test suite on arterial, each test in a process of its own.
# Usage: ANSI_TEST=/path/to/ansi-test tests/ansi.sh [RESULTS [ONLY]]. Writes one line per test to RESULTS.
# ONLY is a file with names of tests or files of the suite, one a line; without it all tests run.
# ARTERIAL: the program to test (./arterial). JOBS: how many tests at once (12). SECONDS_EACH: how long one may take (10).
# ANSI_IMAGE: a file that keeps the loaded suite, so that the next run starts at once. It is made anew if the runner has changed.
# SBCL loads the suite and compares; it answers nothing. Exits 77 if the suite or SBCL is missing, 1 on a failure or crash.
set -u
results=$(realpath -m "${1:-/dev/null}"); only=${2:+$(realpath "$2")}
arterial=$(realpath -m "${ARTERIAL:-$(dirname "$0")/../arterial}"); here=$(realpath "$(dirname "$0")")
sbcl=${SBCL:-sbcl}
if ! command -v "$sbcl" >/dev/null; then echo "SKIP: no SBCL found (set SBCL=/path/to/sbcl)"; exit 77; fi
if [ ! -f "${ANSI_TEST:-}/gclload1.lsp" ]; then echo "SKIP: no ANSI suite (set ANSI_TEST to a checkout of ansi-test)"; exit 77; fi
[ -x "$arterial" ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
[ -z "$only" ] || [ -r "$only" ] || { echo "cannot read $2"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
[ "$results" != /dev/null ] || results=$tmp/results
export ANSI_SUITE=$(realpath "$ANSI_TEST")/
lisp=("$sbcl" --noinform --no-sysinit --no-userinit --disable-debugger)
image=${ANSI_IMAGE:-$tmp/image}
if [ ! -s "$image" ] || [ "$here/ansi.lisp" -nt "$image" ]; then
  ANSI_IMAGE_TO_SAVE=$image.$$ "${lisp[@]}" --load "$here/ansi.lisp" >"$tmp/err" 2>&1 && mv "$image.$$" "$image" || { tail -20 "$tmp/err"; exit 2; }
fi
# Two programs run at once in each process.
"$sbcl" --core "$image" --noinform --end-runtime-options "$arterial" "$tmp" "$results" "$only" $(((${JOBS:-12} + 1) / 2)) "${SECONDS_EACH:-10}" 2>"$tmp/err"
status=$?
# SBCL ends with 1 as well if the runner itself fails; the report leaves its results then unwritten.
if [ $status -gt 1 ] || [ ! -s "$tmp/done" ]; then tail -20 "$tmp/err"; exit 2; fi
exit $status
