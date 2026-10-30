#!/bin/bash
# run.sh <design-dir> <variant> [csim|csynth|both|impl]
#
# Drives one Vitis HLS run for the generality study and prints the two numbers
# that matter: whether C simulation passes, and the achieved initiation interval
# of the design's main loop.
#
#   ./run.sh crypto explicit_cbc csim
#   ./run.sh crypto behavioral    csynth
#   ./run.sh rsa    explicit_mem_L64 both
#
# Variants are named by their config file: syn_<variant>.cfg in the design
# directory. List them with:  ls crypto/syn_*.cfg
#
# Set VITIS_BIN if Vitis is not at the default location:
#   VITIS_BIN=/c/Xilinx/2026.1/Vitis/bin ./run.sh crypto explicit csim
set -u

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
VITIS_BIN=${VITIS_BIN:-C:/Xilinx/2025.1/Vitis/bin}
VPP="$VITIS_BIN/v++.bat"
VRUN="$VITIS_BIN/vitis-run.bat"

dir=$1; var=$2; what=${3:-both}

[ -d "$HERE/$dir" ] || { echo "no such design: $dir"; exit 1; }
mkdir -p "$HERE/logs"
log="$HERE/logs/${dir}_${var}"

# The configs name their sources relatively ("." is the design directory), so
# the run has to happen from inside it.
cd "$HERE/$dir" || exit 1
cfg="syn_$var.cfg"
work="build_$var"
[ -f "$cfg" ] || { echo "no cfg: $dir/$cfg"; echo "available:"; ls syn_*.cfg 2>/dev/null | sed 's/^syn_/  /; s/\.cfg$//'; exit 1; }

if [ "$what" = csim ] || [ "$what" = both ]; then
  echo "### csim  $dir/$var  $(date +%T)"
  "$VRUN" --mode hls --csim --config "$cfg" --work_dir "$work" > "${log}_csim.log" 2>&1
  grep -E "PASS|FAIL|requests |MISMATCH|NOT RETIRED|ERROR" "${log}_csim.log" | head -12
fi

if [ "$what" = csynth ] || [ "$what" = both ]; then
  echo "### csynth $dir/$var  $(date +%T)"
  "$VPP" -c --mode hls --config "$cfg" --work_dir "$work" > "${log}_syn.log" 2>&1
  echo "--- initiation interval by loop:"
  # By loop NAME. The first "Final II" line in the log is usually a reset or
  # load loop, not the design's main loop, so never take it positionally.
  grep -oE "Final II = [0-9]+, Depth = [0-9]+, loop '[A-Za-z_0-9]+'" "${log}_syn.log" | sort -u
  echo "--- loop table:"
  sed -n '/Latency/,/^$/p' "$work/hls/syn/report/csynth.rpt" 2>/dev/null | grep -E "^\s*\|" | head -8 | cut -c1-150
  echo "--- resource estimate:"
  grep -E "^\|Total" "$work/hls/syn/report/csynth.rpt" 2>/dev/null | head -2
  grep -E "ERROR|CRITICAL" "${log}_syn.log" | head -5
fi

if [ "$what" = impl ]; then
  echo "### impl  $dir/$var  $(date +%T)"
  "$VRUN" --mode hls --impl --config "$cfg" --work_dir "$work" > "${log}_impl.log" 2>&1
  echo "--- post-route (Vivado):"
  grep -oE "CP achieved post-synthesis[^<]{0,40}|CP achieved post-implementation[^<]{0,40}|SLICE[^<]{0,20}|LUT[^<]{0,20}|FF[^<]{0,20}" \
      "$work/hls/impl/report/verilog/export_impl.xml" 2>/dev/null | head -12
fi

echo "### done $dir/$var $(date +%T)"
