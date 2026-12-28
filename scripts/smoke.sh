#!/usr/bin/env bash
# Runs the window's self-test in parts, side by side, and prints the failures.
#   scripts/smoke.sh [light|dark|both] [shots-dir] [part...]
# Parts: core core2 render interface panels print commands analysis assistant publish ai terminal parts.
# Without parts the whole test runs, split into groups of about the same length.
set -u
cd "$(dirname "$0")/.."
theme=${1:-light}; shots=${2:-}; shift; shift 2>/dev/null
exe=${NIVELEER_EXE:-build/windows-msvc/bin/niveleer.exe}
if [ $# -gt 0 ]; then groups=("$(IFS=,; echo "$*")"); else
  groups=(core render interface,commands panels,print,publish,terminal analysis,core2 assistant,ai,parts); fi
[ "$theme" = both ] && themes="light dark" || themes=$theme
out=$(mktemp -d); rc=0
for t in $themes; do
  pids=()
  for i in "${!groups[@]}"; do
    s=$SECONDS
    ( NIVELEER_THEME=$t NIVELEER_SCRIPTED_ID=$t$i NIVELEER_SMOKE_PARTS=${groups[$i]} \
      NIVELEER_SMOKE_SHOTS=${shots:+$shots/$t} "$exe" --smoke-test > "$out/$t-$i.log" 2>&1
      echo "exit $? after $((SECONDS - s)) s" >> "$out/$t-$i.log" ) &
    pids+=($!)
  done
  wait "${pids[@]}"
  for i in "${!groups[@]}"; do
    echo "[$t] ${groups[$i]}: $(grep -c '^ok' "$out/$t-$i.log") ok, $(tail -1 "$out/$t-$i.log")"
    grep -A3 '^FAIL\|CRASH' "$out/$t-$i.log"
    grep -q 'SMOKE TEST PASSED' "$out/$t-$i.log" || { rc=1; echo "  log: $out/$t-$i.log"; tail -3 "$out/$t-$i.log"; }
  done
done
exit $rc
