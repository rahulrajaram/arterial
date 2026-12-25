# Sourced by the checks that run arterial.
# judge STATUS OUTPUT: sets `got` to the output, to `refused`, or to what is wrong. The status must go with the output:
# 1 if a line reports an error, else 0; 3 for a refusal (spec/reports.md).
judge() {
  local due=0
  [[ $'\n'$2 != *$'\nERROR '* ]] || due=1
  case $1 in
    "$due") got=$2 ;;
    3) got=refused ;;
    0|1) got="status $1, which does not go with: $2" ;;
    *) got="crash or timeout, status $1" ;;
  esac
}
export -f judge
