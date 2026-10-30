# elab_check.tcl -- fast RTL elaboration check of ibex_soc (no IP, no place & route).
#
#   vivado -mode batch -source scripts/elab_check.tcl
#
# Catches missing source files, port mismatches and parameter errors in seconds
# instead of waiting for a full synthesis run.

set script_dir [file dirname [file normalize [info script]]]
source $script_dir/sources.tcl

set part xcku5p-ffvb676-2-e
set outdir [file join $script_dir .. build elab]
file mkdir $outdir

create_project -in_memory -part $part

# Include dirs and defines must be set before read_verilog: the in-memory flow
# parses each file as it is read.
set_property include_dirs $inc_dirs [current_fileset]
set_property verilog_define {SYNTHESIS} [current_fileset]

foreach f $ibex_srcs { read_verilog -sv $f }
foreach f $soc_srcs {
  if {[string match *.v $f]} { read_verilog $f } else { read_verilog -sv $f }
}

synth_design -rtl -top ibex_soc -part $part -name rtl_check

puts "ELAB_CHECK_PASSED"
