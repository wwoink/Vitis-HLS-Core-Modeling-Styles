# build_bitstream.tcl -- non-project Vivado flow for ibex_soc_top on the KCU116.
#
#   vivado -mode batch -source scripts/build_bitstream.tcl
#   vivado -mode batch -source scripts/build_bitstream.tcl -tclargs 50
#   vivado -mode batch -source scripts/build_bitstream.tcl -tclargs 100 coremark.mem
#
# tclargs:
#   1. core clock in MHz (default 100). The MMCM VCO is fixed at 1200 MHz, so
#      any divisor of 1200 between 1200/128 and 1200/1 works; useful values for
#      an Fmax sweep are 50, 75, 100, 120, 150.
#   2. optional XPM .mem image to bake into the BRAM at synthesis time. Leave it
#      out to load the program over JTAG instead (the normal flow).
#
# Outputs land in build/: ibex_soc_top.bit plus timing and utilisation reports.

set script_dir [file dirname [file normalize [info script]]]
set proj_root  [file normalize [file join $script_dir ..]]
source $script_dir/sources.tcl

set part      xcku5p-ffvb676-2-e
set core_mhz  100
set mem_init  "none"

source $script_dir/mmcm_solve.tcl

if {[llength $argv] >= 1} { set core_mhz [lindex $argv 0] }
# argv[1] is the optional .mem image. "directive" is a keyword introduced later,
# not a filename -- guard against consuming it as one.
if {[llength $argv] >= 2 && [lindex $argv 1] ne "directive"} {
    set mem_init [file normalize [lindex $argv 1]]
}

# Solve the MMCM for whatever clock was asked for. The achieved frequency is
# what the timing report is against, so report both when they differ.
lassign [mmcm_solve $core_mhz] clkfb_x8 clkout0_x8 achieved_mhz
puts [format "### Clock: requested %s MHz -> M=%.3f D=%.3f VCO=%.1f MHz -> achieved %.3f MHz" \
          $core_mhz [expr {$clkfb_x8/8.0}] [expr {$clkout0_x8/8.0}] \
          [expr {300.0*$clkfb_x8/8.0}] $achieved_mhz]

# A sweep builds the same design many times; keeping every run in build/ would
# leave only the last one. Non-100 MHz builds therefore go to build_<mhz>mhz/ and
# the default 100 MHz build keeps its historical path.
# The implementation directive is parsed HERE, not at the implementation step,
# because the output directory depends on it: a directive build must never
# overwrite the default-flow artifacts a published number was measured from.
set impl_directive ""
for {set i 0} {$i < [llength $argv]} {incr i} {
    if {[lindex $argv $i] eq "directive" && $i + 1 < [llength $argv]} {
        set impl_directive [lindex $argv [expr {$i + 1}]]
    }
}
set _sfx ""
if {$impl_directive ne ""} { set _sfx "_[string tolower $impl_directive]" }

if {$core_mhz == 100} {
    set outdir $proj_root/build$_sfx
} else {
    set outdir $proj_root/build_${core_mhz}mhz$_sfx
}
set ipdir  $outdir/ip
file mkdir $outdir

# The in-memory project starts empty every run, so create_ip always fires. If a
# previous build left its output behind, Vivado sidesteps the collision by
# generating into jtag_axi_0_1/ and then fails looking for the DCP under the
# original name. Start from a clean IP directory instead.
file delete -force $ipdir
file mkdir $ipdir

puts "### Building ibex_soc_top: core clock ${core_mhz} MHz, mem_init = $mem_init"

create_project -in_memory -part $part

# Include dirs and defines must be set before read_verilog -- the in-memory
# flow parses each file as it is read.
set_property include_dirs $inc_dirs [current_fileset]
set_property verilog_define {SYNTHESIS} [current_fileset]

foreach f $ibex_srcs { read_verilog -sv $f }
foreach f [concat $soc_srcs $top_srcs] {
  if {[string match *.v $f]} { read_verilog $f } else { read_verilog -sv $f }
}

# ---------------------------------------------------------------- JTAG-to-AXI
# The same host interface the HLS core already uses, so run_coremark_ibex.tcl
# is the existing XSCT flow with a different set of register offsets.
if {[llength [get_ips -quiet jtag_axi_0]] == 0} {
  create_ip -name jtag_axi -vendor xilinx.com -library ip \
            -module_name jtag_axi_0 -dir $ipdir
  set_property -dict [list \
    CONFIG.PROTOCOL         {0} \
    CONFIG.M_AXI_ADDR_WIDTH {32} \
    CONFIG.M_AXI_DATA_WIDTH {32} \
    CONFIG.M_AXI_ID_WIDTH   {1} \
    CONFIG.M_HAS_BURST      {1} \
  ] [get_ips jtag_axi_0]
}
generate_target all [get_ips jtag_axi_0]
synth_ip [get_ips jtag_axi_0]

read_xdc $proj_root/constraints/kcu116_ibex.xdc

# ----------------------------------------------------------------- synthesis
synth_design -top ibex_soc_top -part $part \
  -generic CoreMhz=$core_mhz \
  -generic ClkFbMultX8=$clkfb_x8 \
  -generic ClkOut0DivX8=$clkout0_x8 \
  -generic MemInitFile=\"$mem_init\"

write_checkpoint -force $outdir/post_synth.dcp
report_utilization -file $outdir/post_synth_util.rpt

# ------------------------------------------------------------ implementation
# Optional implementation directive, given as:  -tclargs <mhz> directive Explore
#
# Empty reproduces the historical flow exactly -- four steps at Vivado's default
# directives, which is how every published Ibex number was measured. The HLS
# cores' default launch_runs flow runs the same four steps at the same default
# directives, so the two are comparable; passing "Explore" here is what makes
# them comparable AGAIN once the HLS side is built with a performance strategy.
# Per-step directive combos.
#
# Vivado's named strategies (Performance_ExplorePostRoutePhysOpt and friends)
# exist only in the project flow. This is a non-project script, so the same
# effort has to be expressed as directives on each step -- and the legal
# directive names differ per step, which is why a single name cannot just be
# passed to all four. These combos approximate the named strategies so every
# core is offered the same set of options.
switch -- $impl_directive {
    "Explore" {
        set d_opt Explore ; set d_place Explore ; set d_phys Explore ; set d_route Explore
    }
    "NetDelay" {
        set d_opt Explore ; set d_place ExtraNetDelay_high ; set d_phys Explore ; set d_route Explore
    }
    "TimingOpt" {
        set d_opt Explore ; set d_place ExtraTimingOpt ; set d_phys AggressiveExplore ; set d_route NoTimingRelaxation
    }
    default {
        set d_opt "" ; set d_place "" ; set d_phys "" ; set d_route ""
    }
}
if {$d_opt ne ""} {
    puts "### implementation combo: $impl_directive (opt=$d_opt place=$d_place phys=$d_phys route=$d_route)"
    opt_design       -directive $d_opt
    place_design     -directive $d_place
    phys_opt_design  -directive $d_phys
    route_design     -directive $d_route
    # Post-route physical optimization, matching the HLS side's
    # Performance_ExplorePostRoutePhysOpt.
    phys_opt_design  -directive $d_phys
} else {
    puts "### implementation combo: Vivado default"
    opt_design
    place_design
    phys_opt_design
    route_design
}

write_checkpoint -force $outdir/post_route.dcp
report_timing_summary -file $outdir/post_route_timing.rpt
report_utilization    -file $outdir/post_route_util.rpt

# Ibex on its own, so the comparison against the HLS core's numbers is like
# for like and not inflated by the AXI bridge or the RAM.
report_utilization -cells [get_cells u_soc/u_ibex] -file $outdir/ibex_only_util.rpt

set wns [get_property SLACK [get_timing_paths -delay_type max]]
set whs [get_property SLACK [get_timing_paths -delay_type min]]
set met [expr {($wns >= 0 && $whs >= 0) ? 1 : 0}]
puts [format "### Timing: WNS = %s ns, WHS = %s ns @ %.3f MHz" $wns $whs $achieved_mhz]

# Where the critical path actually is. A path inside the AXI fabric or the RAM
# is not a core Fmax, and the sweep result would be misleading without saying so.
set worst [lindex [get_timing_paths -delay_type max -max_paths 1] 0]
if {$worst ne ""} {
    puts "### Critical path: [get_property STARTPOINT_PIN $worst] -> [get_property ENDPOINT_PIN $worst]"
}

# Only spend the time writing a bitstream for a build that is actually usable.
# A sweep does many failing builds on the way up.
if {$met} {
    write_bitstream -force $outdir/ibex_soc_top.bit
}

# One machine-readable line for scripts/fmax_sweep.ps1 to parse.
puts [format "### FMAX_RESULT core=ibex requested=%s achieved=%.3f wns=%s whs=%s met=%d" \
          $core_mhz $achieved_mhz $wns $whs $met]

if {!$met} {
  puts "### WARNING: timing NOT met at ${core_mhz} MHz -- no bitstream written."
} else {
  puts "### BUILD_OK: $outdir/ibex_soc_top.bit meets timing at ${core_mhz} MHz"
}
