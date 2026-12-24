#!/usr/bin/env bash
# Compares every instruction form with GNU as, byte for byte. Run from anywhere after
#   blood build x64_conformance.main -o PROGRAM
# as: pkg/x64/conformance/run.sh PROGRAM
set -euo pipefail
program=$(realpath "$1")
for tool in as objcopy objdump xxd; do command -v $tool >/dev/null || { echo "SKIP: $tool not found"; exit 0; }; done
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
"$program" >"$tmp/all"
count=$(wc -l <"$tmp/all")
[ "$count" -ge 20000 ] || { echo "FAIL: only $count forms were written; expected more than 20000"; exit 1; }
cut -d'|' -f1 "$tmp/all" | xxd -r -p >"$tmp/ours"
{ echo ".intel_syntax noprefix"; cut -d'|' -f2 "$tmp/all"; } >"$tmp/all.s"
as --64 -o "$tmp/all.o" "$tmp/all.s"
objcopy -O binary -j .text "$tmp/all.o" "$tmp/theirs"
if cmp -s "$tmp/ours" "$tmp/theirs"; then echo "ok: $count forms match GNU as"; exit 0; fi
for f in ours theirs; do objdump -D -b binary -m i386:x86-64 -M intel "$tmp/$f" >"$tmp/$f.txt"; done
diff "$tmp/ours.txt" "$tmp/theirs.txt" | head -20 || true
echo "FAIL: encodings differ from GNU as"; exit 1
