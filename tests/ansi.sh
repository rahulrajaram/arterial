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
identity_file="$image.identity"
runner_shell_sha=$(sha256sum "$here/ansi.sh" 2>/dev/null | awk '{print $1}')
runner_lisp_sha=$(sha256sum "$here/ansi.lisp" 2>/dev/null | awk '{print $1}')
[ -n "$runner_shell_sha" ] && [ -n "$runner_lisp_sha" ] || { echo "cannot identify the ANSI runner"; exit 2; }
sbcl_path=$(command -v "$sbcl") || { echo "cannot identify SBCL"; exit 2; }
sbcl_path=$(realpath "$sbcl_path")
sbcl_version=$("$sbcl" --noinform --no-sysinit --no-userinit --disable-debugger --eval '(write-line (lisp-implementation-version))' --quit 2>"$tmp/sbcl-version.err") || { tail -20 "$tmp/sbcl-version.err"; exit 2; }
suite_path=$(realpath "$ANSI_TEST")
suite_revision=non-git
suite_tracked_sha=unversioned
suite_untracked_sha=unversioned
suite_tree_sha=unversioned
if command -v git >/dev/null && git -C "$suite_path" rev-parse --verify HEAD >/dev/null 2>&1; then
  suite_revision=$(git -C "$suite_path" rev-parse --verify HEAD 2>/dev/null) || suite_revision=non-git
  if [ "$suite_revision" != non-git ] && git -C "$suite_path" diff --binary HEAD >"$tmp/suite-diff" 2>/dev/null && git -C "$suite_path" ls-files --others --exclude-standard -z >"$tmp/suite-untracked" 2>/dev/null; then
    suite_tracked_sha=$(sha256sum "$tmp/suite-diff" | awk '{print $1}')
    : >"$tmp/suite-untracked-hashes"
    suite_hash_error=0
    while IFS= read -r -d '' rel; do
      if [ -f "$suite_path/$rel" ]; then sha256sum -- "$suite_path/$rel" >>"$tmp/suite-untracked-hashes" || suite_hash_error=1
      else suite_hash_error=1; fi
    done <"$tmp/suite-untracked"
    if [ "$suite_hash_error" -eq 0 ]; then suite_untracked_sha=$(sha256sum "$tmp/suite-untracked-hashes" | awk '{print $1}')
    else suite_revision=non-git; suite_tracked_sha=unversioned; suite_untracked_sha=unversioned; fi
  else
    suite_revision=non-git
  fi
fi
if [ "$suite_revision" = non-git ]; then
  suite_tree_sha=$(find "$suite_path" -name .git -prune -o -type f -print0 | LC_ALL=C sort -z | xargs -0 -r sha256sum | sha256sum | awk '{print $1}')
fi
cache_identity=$(printf '%s\n' "$runner_shell_sha" "$runner_lisp_sha" "$suite_path" "$suite_revision" "$suite_tracked_sha" "$suite_untracked_sha" "$suite_tree_sha" "$sbcl_path" "$sbcl_version" | sha256sum | awk '{print $1}')
cache_current=0
if [ -s "$image" ] && [ -s "$identity_file" ] && [ "$(cat "$identity_file")" = "$cache_identity" ]; then cache_current=1; fi
if [ "$cache_current" -eq 0 ]; then
  image_tmp="$image.$$"; identity_tmp="$identity_file.$$"
  rm -f -- "$image_tmp" "$identity_tmp"
  if ANSI_IMAGE_TO_SAVE="$image_tmp" "${lisp[@]}" --load "$here/ansi.lisp" >"$tmp/err" 2>&1; then
    if [ ! -s "$image_tmp" ]; then rm -f -- "$image_tmp" "$identity_tmp"; tail -20 "$tmp/err"; exit 2; fi
    if ! mv -f -- "$image_tmp" "$image"; then rm -f -- "$image_tmp" "$identity_tmp"; tail -20 "$tmp/err"; exit 2; fi
    if ! printf '%s\n' "$cache_identity" >"$identity_tmp" || ! mv -f -- "$identity_tmp" "$identity_file"; then rm -f -- "$image_tmp" "$identity_tmp"; echo "cannot write ANSI image identity"; exit 2; fi
  else
    rm -f -- "$image_tmp" "$identity_tmp"
    tail -20 "$tmp/err"
    exit 2
  fi
fi
# The tests of files read the files of the suite's sandbox, and write there through the host CLTEST. Every program gets a
# copy of its own, taken from the suite's commit where there is one: the checkout's sandbox is shared, and tests change it.
export ANSI_SANDBOX=$tmp/sandbox
if [ "$suite_revision" != non-git ]; then
  git -C "$suite_path" archive "$suite_revision" sandbox | tar -x -C "$tmp" || { echo "cannot copy the suite's sandbox"; exit 2; }
else
  cp -R "$suite_path/sandbox" "$ANSI_SANDBOX" || { echo "cannot copy the suite's sandbox"; exit 2; }
fi
# Two programs run at once in each process.
"$sbcl" --core "$image" --noinform --end-runtime-options "$arterial" "$tmp" "$results" "$only" $(((${JOBS:-12} + 1) / 2)) "${SECONDS_EACH:-10}" 2>"$tmp/err"
status=$?
# SBCL ends with 1 as well if the runner itself fails; the report leaves its results then unwritten.
if [ $status -gt 1 ] || [ ! -s "$tmp/done" ]; then tail -20 "$tmp/err"; exit 2; fi
exit $status
