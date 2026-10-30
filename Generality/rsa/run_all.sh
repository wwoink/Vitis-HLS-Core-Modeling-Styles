#!/bin/bash
# run_all.sh <list-file> [csim|csynth|both] [cap-seconds]
#
# Drives a list of RSA variants through ../run.sh one at a time, with a
# per-variant wall-clock cap so that one unsynthesizable configuration cannot
# consume the whole night. A variant that times out is recorded as such: for the
# behavioural description at large operand lengths, failing to synthesize within
# a bounded time is itself the result being measured.
#
#   ls syn_*.cfg | sed 's/^syn_//; s/\.cfg$//' > all.txt
#   ./run_all.sh all.txt csim
set -u

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
list=$1
what=${2:-both}
cap=${3:-5400}            # seconds per variant

prog="$HERE/progress_${what}.txt"
: > "$prog"

while read -r v; do
  [ -z "$v" ] && continue
  start=$(date +%s)
  echo "=== $v  start $(date +%T)" | tee -a "$prog"
  timeout "$cap" bash "$HERE/../run.sh" rsa "$v" "$what" > "$HERE/out_${v}_${what}.txt" 2>&1
  rc=$?
  el=$(( $(date +%s) - start ))
  if [ $rc -eq 124 ]; then
    echo "    TIMEOUT after ${el}s" | tee -a "$prog"
  elif [ $rc -ne 0 ]; then
    echo "    exit $rc after ${el}s" | tee -a "$prog"
  else
    echo "    ok ${el}s" | tee -a "$prog"
  fi
  grep -E "RSA PASS|RSA FAIL|Final II|exceeds the target" \
      "$HERE/out_${v}_${what}.txt" 2>/dev/null | head -6 | sed 's/^/    /' \
      | tee -a "$prog"
done < "$list"

echo "=== all done $(date +%T)" | tee -a "$prog"
