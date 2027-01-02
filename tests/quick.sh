#!/usr/bin/env bash
# The check to run after every edit: builds, then runs every kind of check at a reduced size, all at the same time.
# Stops at the first failure and says how to run that program again. It does not replace the full checks before a merge.
# Usage: tests/quick.sh. BLOOD_DB=DIR is where Blood keeps its databases (a fast disk helps); it can be deleted at any time. Exits 77 if a check lacked its tool.
set -um # -m: each check is a process group of its own, so that it can be stopped with all it started
cd "$(dirname "$0")/.."
start=${EPOCHREALTIME/./} out=build/quick
db=${BLOOD_DB:-.blood-quick}
rm -rf "$out"; mkdir -p "$out/stress" "$db"/{build,stress}
# The checks run ./arterial from the directory above their own, so this one gives them the stress build.
ln -s "$PWD/tests" "$PWD/spec" "$out/stress/"
# The checks write thousands of small files, which on a busy disk takes most of their time. What Blood writes is large, and stays there.
disk=${TMPDIR:-/tmp} memory=$(mktemp -d /dev/shm/arterial-quick.XXXXXX 2>/dev/null) || memory=
trap '[ -z "$memory" ] || rm -rf "$memory"' EXIT
seconds() { printf '%d.%d' $(($1 / 1000000)) $(($1 / 100000 % 10)); }
since() { seconds $((${EPOCHREALTIME/./} - start)); }

declare -A name=() began=()
slowest= longest=0
run() { # name, command...: starts a check
  (
    # 6 GiB for each process, so that a program that never stops allocating cannot fill the machine. Most of what counts is only
    # reserved: 4 GiB are too few for arterial to refuse a circular object, and unit tests need more than 6 for several heaps.
    case $1 in unit-*) ;; *) ulimit -d 6291456 2>/dev/null ;; esac
    TMPDIR=${memory:-$disk} FAILED=$PWD/$out/$1.lisp "${@:2}"
  ) >"$out/$1.log" 2>&1 &
  name[$!]=$1 began[$1]=${EPOCHREALTIME/./}
}
# One database each, because two builds in one cancel each other. --foreground keeps Blood in the group.
compile() { TMPDIR=$disk timeout --foreground 100 blood --db "$db/$1" "${@:2}"; }
# The test programs that Blood starts are in groups of their own and outlive it, so find them while it still runs.
below() { # pid...: every process they started
  ps -eo pid=,ppid= | awk -v roots="$*" '{ parent[$1] = $2 } END { n = split(roots, r); for (i = 1; i <= n; i++) root[r[i]] = 1
    for (p in parent) for (q = parent[p]; q in parent; q = parent[q]) if (q in root) { print p; break } }'
}
stop() {
  local all; all=$(below "${!name[@]}")
  for pid in "${!name[@]}"; do kill -- "-$pid" 2>/dev/null; done
  [ -z "$all" ] || kill -KILL $all 2>/dev/null
  wait 2>/dev/null
}
trap 'stop; exit 130' INT TERM

run build compile build build arterial.main -o arterial
run build-stress compile stress build arterial_stress.main -o "$out/stress/arterial"
run prelude_parens tests/prelude_parens.py
run stores tests/stores.py
# Optimized, the unit tests need a third of the time, with the same traps. Blood then runs one after the other, so there are several of it.
mapfile -t files < <(grep -lrE '^test "' --include='*.blood' src pkg | sort)
# When a source file is added, Blood 0.0.24 tests without its cache from then on, so each list of files has its own databases.
list=$(find src pkg -name '*.blood' | LC_ALL=C sort | cksum | cut -d' ' -f1)
parts=8
for ((i = 0; i < parts; i++)); do
  part=(); targs=()
  for ((j = i; j < ${#files[@]}; j += parts)); do
    f=${files[j]}; part+=("$f")
    case $f in
      src/collector_tests.blood) targs+=(--timeout='arterial.every part of every form survives a collection while the parts before it are read=120') ;;
      src/read_structure_tests.blood)
        targs+=(--timeout='arterial.a wrong #S is an error of the reader or of the constructor, and one that is left out can be of any kind=120')
        targs+=(--timeout='arterial.#. puts the value of a form in its place, from left to right and from the inside out=120') ;;
      src/types_tests.blood) targs+=(--timeout='arterial.a class is a type wherever its name is one=120') ;;
    esac
  done
  run "unit-$((i + 1))" compile "unit-$list-$((i + 1))" test "${part[@]}" --skip-tag full --release "${targs[@]}"
done
status=0
while [ ${#name[@]} -gt 0 ]; do
  wait -n -p pid "${!name[@]}"; code=$?
  check=${name[$pid]}; unset "name[$pid]"
  took=$((${EPOCHREALTIME/./} - began[$check]))
  if [ $took -gt $longest ]; then longest=$took slowest=$check; fi
  case $code in
    0) printf '%5s s  ok    %-15s %s\n' "$(since)" "$check" "$(tail -1 "$out/$check.log")" ;;
    77) printf '%5s s  SKIP  %-15s %s\n' "$(since)" "$check" "$(tail -1 "$out/$check.log")"; status=77; continue ;;
    *) stop
       printf '%5s s  FAIL  %s\n' "$(since)" "$check"
       grep -v '^ok ' "$out/$check.log" | head -30
       case $check in *-stress) program=$out/stress/arterial ;; *) program=./arterial ;; esac
       if [ -e "$out/$check.lisp" ]; then echo "again: $program $out/$check.lisp"; else echo "all of it: $out/$check.log"; fi
       exit 1 ;;
  esac
  case $check in
    build)
      run standard tests/standard.sh
      run status tests/status.sh
      run values tests/values.sh
      run classes tests/classes.sh
      EVERY=4 run symbols tests/symbols.sh
      run memory-map tests/memory-map.sh
      run output tests/output.sh
      run cli tests/cli.sh
      run function-values tests/function-values.sh 200
      run reports tests/reports.py
      SAMPLE=1 run messages tests/messages.py
      run numbers tests/numbers.py
      run kinds tests/kinds.py
      run image tests/image.py
      run compare tests/compare.sh 4 300
      run grammar tests/grammar.sh 200 ;;
    build-stress)
      run standard-stress "$out/stress/tests/standard.sh"
      run values-stress "$out/stress/tests/values.sh"
      run reports-stress tests/reports.py "$out/stress/arterial" ;;
  esac
done
echo "quick: $(since) s; slowest part: $slowest, $(seconds $longest) s."
echo "Left out: grammar.sh and function-values.sh past 200 cases, three of four names in symbols.sh, two of three calls in messages.py, compare.sh past 4 seeds, the rest of stress.sh, unit tests tagged \"full\", ansi.sh, benchmarks."
exit $status
