#!/usr/bin/env bash
# CI helper: turns the important part of a failed step's log into GitHub error
# annotations, which are readable on the run page and through the public API.
#   scripts/ci-annotate.sh <log> <title>
# Takes the compiler and linker errors, the failed tests, and the tails of the
# vcpkg build logs the output points to.
log="$1"
title="${2:-failure}"
[ -f "$log" ] || exit 0

emit() {  # one annotation of up to 60 lines
  local body
  body=$(head -c 60000 | sed -e 's/%/%25/g' -e 's/\r//g' | awk 'BEGIN{ORS="%0A"} {print}')
  [ -n "$body" ] && echo "::error title=$title::$body"
}

grep -nE "error:|error [A-Z]+[0-9]+|undefined reference|ld: |FAILED|Error [0-9]+|CMake Error|failed with|\*\*\*Failed|Could not|not found" "$log" \
  | grep -vE "^\s*$" | head -60 | emit

# vcpkg: "See logs for more information:" followed by the log paths.
grep -oE "/[^ ]*buildtrees/[^ ]*\.log" "$log" | sort -u | head -4 | while read -r f; do
  [ -f "$f" ] && { echo "== $f"; tail -n 50 "$f"; } | emit
done

# The end of the log, for anything the patterns miss.
tail -n 40 "$log" | emit
