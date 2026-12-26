#!/usr/bin/env bash
# No memory of a running program may be both writable and executable. Reads Linux's map of ./arterial while it runs an endless loop.
# Usage: tests/memory-map.sh. ARTERIAL is the program under test, ./arterial by default.
set -u
cd "$(dirname "$0")/.."
tmp=$(mktemp -d); pid=
trap '[ -z "$pid" ] || { kill -KILL "$pid"; wait "$pid"; } 2>/dev/null; rm -rf "$tmp"' EXIT
echo '(car (quote (1))) (tagbody again (go again))' >"$tmp/loop.lisp"
"${ARTERIAL:-./arterial}" --print-values "$tmp/loop.lisp" >"$tmp/out" 2>&1 & pid=$!
# The first value is printed by code already installed, so the maps are complete from then on.
for _ in $(seq 200); do [ -s "$tmp/out" ] && break; sleep 0.05; done
maps=$(cat "/proc/$pid/maps") || { echo "memory-map: the program ended"; exit 1; }
both=$(grep -E '^[^ ]+ .wx' <<<"$maps")
[ -z "$both" ] || { echo "$both"; echo "memory-map: writable and executable at once"; exit 1; }
# Without this the check would pass on a program that generates no code.
grep -qE '^[^ ]+ r-xs .*memfd' <<<"$maps" || { echo "$maps"; echo "memory-map: no generated code found"; exit 1; }
echo "memory-map: nothing is writable and executable at once"
