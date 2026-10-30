#==============================================================================
# build_hls_bitstream.tcl -- Vivado project + block design + bitstream for the
# pipelined HLS softcore on the KCU116 (xcku5p-ffvb676-2-e).
#
#   vivado -mode batch -source hw/scripts/build_hls_bitstream.tcl
#   vivado -mode batch -source hw/scripts/build_hls_bitstream.tcl -tclargs bd_only
#   vivado -mode batch -source hw/scripts/build_hls_bitstream.tcl -tclargs force mhz 150
#
# tclargs:
#   bd_only   stop after creating and validating the block design (fast, and
#             what you want while iterating on the wiring)
#
# This is a real project, not a non-project flow, so you can open it in the GUI
# and inspect the block design:
#   vivado hw/build/hls_kcu116/hls_kcu116.xpr
#
# Re-run C Synthesis and re-export the IP from Vitis HLS first -- this reads the
# exported IP out of Pipelined_Core/hls/impl/ip.
#==============================================================================

set script_dir [file dirname [file normalize [info script]]]
set hw_root    [file normalize [file join $script_dir ..]]
set repo_root  [file normalize [file join $hw_root ..]]

set part      xcku5p-ffvb676-2-e

# Which HLS core to wrap. Both present the identical riscv_step interface --
# Select with -tclargs: "algorithmic", "ii1", or nothing (default: pipelined).
#
# "pipelined" is THE pipelined core: the byte-lane, II=1 design in
# src/pipelined_core.cpp. It reaches II=1 by presenting the data memory as four
# byte-wide ports instead of one 32-bit port, removing the sub-word store's
# read-modify-write. That changes the top-level port list, so it needs
# hls_bram_glue_lanes rather than hls_bram_glue -- see create_hls_bd's `lanes`.
#
# The earlier word-port II=2 revision is archived at
# src/archive/pipelined_core_ii2_wordport.cpp and still builds, as target
# "pipelined_ii2", because the paper's byte-lane table reports the two as
# successive versions of one core and both must stay reproducible.
#
# "ii1" remains as an alias for "pipelined" so existing scripts keep working.
# The project directory keeps its historical ii1_kcu116 name so that today's
# measured builds and bitstreams stay valid; only the target name changed.
set core "pipelined"
if {[lsearch -exact $argv algorithmic] >= 0}   { set core "algorithmic" }
if {[lsearch -exact $argv ii1] >= 0}           { set core "pipelined" }
if {[lsearch -exact $argv pipelined_ii2] >= 0} { set core "pipelined_ii2" }
if {[lsearch -exact $argv pipelined_strb] >= 0} { set core "pipelined_strb" }
if {[lsearch -exact $argv pipelined_compact] >= 0} { set core "pipelined_compact" }
if {[lsearch -exact $argv pipelined_cuts] >= 0} { set core "pipelined_cuts" }
if {[lsearch -exact $argv pipelined_cuts3] >= 0} { set core "pipelined_cuts3" }
if {[lsearch -exact $argv pipelined_cuts10] >= 0} { set core "pipelined_cuts10" }
if {[lsearch -exact $argv pipelined_fix] >= 0} { set core "pipelined_fix" }
if {[lsearch -exact $argv pipelined_rfram8] >= 0} { set core "pipelined_rfram8" }
if {[lsearch -exact $argv pipelined_rfram9] >= 0} { set core "pipelined_rfram9" }
if {[lsearch -exact $argv pipelined_rfram] >= 0} { set core "pipelined_rfram" }

set lanes 0
if {$core eq "algorithmic"} {
    set proj_name algo_kcu116
    set core_id   0xC0DE0002
    set bd_name   algo_soc
    set ip_repo   [file normalize [file join $repo_root .. Algorithmic_Core \
                                       hls_algo_build hls impl ip]]
} elseif {$core eq "pipelined_fix"} {
    # The published byte-lane II=1 core with the trap wrong-path fix: execute
    # does not see ID/EX on the cycle a registered trap/MRET redirect is
    # taken, so the instruction behind the trap no longer commits. Same
    # source otherwise (src/pipelined_core.cpp), same 8 ns HLS target, and
    # all eight benchmarks retire identical cycles. New core ID so the run
    # scripts cannot confuse a fixed bitstream with a pre-fix one.
    set proj_name ii1f_kcu116
    set core_id   0xC0DE000C
    set bd_name   ii1f_soc
    set lanes     1
    set ip_repo   [file normalize [file join $repo_root \
                                       ii1 build_byte8fix hls impl ip]]
} elseif {$core eq "pipelined_rfram8"} {
    # RAM register file, 8 ns HLS clock target (csynth tag "rfram8").
    # Tighter target than the 10 ns build: more pipeline registers, so
    # more flip-flops but a shorter path between them.
    set proj_name rf8_kcu116
    set core_id   0xC0DE000A
    set bd_name   rf8_soc
    set lanes     2
    set ip_repo   [file normalize [file join $repo_root \
                                       core_cuts st_build_syn_rfram8 hls impl ip]]
} elseif {$core eq "pipelined_rfram9"} {
    # RAM register file, 9 ns HLS clock target (csynth tag "rfram9").
    # Tighter target than the 10 ns build: more pipeline registers, so
    # more flip-flops but a shorter path between them.
    set proj_name rf9_kcu116
    set core_id   0xC0DE000B
    set bd_name   rf9_soc
    set lanes     2
    set ip_repo   [file normalize [file join $repo_root \
                                       core_cuts st_build_syn_rfram9 hls impl ip]]
} elseif {$core eq "pipelined_rfram"} {
    # Branch resolution moved to EX, which lets the register file live in
    # two mirrored LUT-RAMs instead of 1,024 flip-flops (csynth tag
    # "rfram", 10 ns target). Still II=1. Cycle counts differ from every
    # core above: the branch penalty is two cycles, not one.
    set proj_name rfr_kcu116
    set core_id   0xC0DE0009
    set bd_name   rfr_soc
    set lanes     2
    set ip_repo   [file normalize [file join $repo_root \
                                       core_cuts st_build_syn_rfram hls impl ip]]
} elseif {$core eq "pipelined_cuts10"} {
    # Round 3 sources, synthesized with a 10 ns HLS clock target instead of
    # 8 ns: same C, same II=1 schedule, but Vitis registers far fewer
    # duplicate copies between its pipeline stages (csynth tag "ck10").
    set proj_name cut10_kcu116
    set core_id   0xC0DE0008
    set bd_name   cut10_soc
    set lanes     2
    set ip_repo   [file normalize [file join $repo_root \
                                       core_cuts st_build_syn_ck10 hls impl ip]]
} elseif {$core eq "pipelined_cuts3"} {
    # Round 3 (core_cuts/, csynth tag "r3"): shifter + ALU, trap wrong-path
    # fix, one CSR write path, no regfile reset, trap-target flag.
    set proj_name cut3_kcu116
    set core_id   0xC0DE0007
    set bd_name   cut3_soc
    set lanes     2
    set ip_repo   [file normalize [file join $repo_root \
                                       core_cuts st_build_syn_r3 hls impl ip]]
} elseif {$core eq "pipelined_cuts"} {
    # Compact core plus the round-2 area cuts (core_cuts/: shared shifter,
    # shared ALU; decode-once measured and left off), csynth tag "sa".
    set proj_name cut_kcu116
    set core_id   0xC0DE0006
    set bd_name   cut_soc
    set lanes     2
    set ip_repo   [file normalize [file join $repo_root \
                                       core_cuts st_build_syn_sa hls impl ip]]
} elseif {$core eq "pipelined_compact"} {
    # Compact core (core_merged/): the single-port write-strobe memory plus the
    # measured area cuts (UART/CLINT decode off, sink CSRs, 32-bit counters,
    # duplicate ID forward mux removed), all baked into the exported IP.
    # Short project name: the .Xil temp path must stay under 146 characters.
    set proj_name cmp_kcu116
    set core_id   0xC0DE0005
    set bd_name   cmp_soc
    set lanes     2
    set ip_repo   [file normalize [file join $repo_root \
                                       core_merged st_build_syn_strobe hls impl ip]]
} elseif {$core eq "pipelined_strb"} {
    # Single-port write-strobe core (core_strobe/, CFG_DMEM_IMPL=1): II=1 with one
    # 36-bit data-memory port whose top four bits drive the BRAM byte enables.
    # New core ID so the runners cannot confuse it with the byte-lane build.
    set proj_name strb_kcu116
    set core_id   0xC0DE0004
    set bd_name   strb_soc
    set lanes     2
    set ip_repo   [file normalize [file join $repo_root \
                                       core_strobe st_build_syn_strobe hls impl ip]]
} elseif {$core eq "pipelined_ii2"} {
    # Archived word-port revision. Keeps 0xC0DE0001, the ID its published
    # numbers were measured with, so the two revisions stay distinguishable by
    # the runners' core-ID guard if both are ever built.
    set proj_name hls_kcu116
    set core_id   0xC0DE0001
    set bd_name   hls_soc
    set ip_repo   [file join $repo_root Pipelined_Core hls impl ip]
} else {
    set proj_name ii1_kcu116
    set core_id   0xC0DE0003
    set bd_name   ii1_soc
    set lanes     1
    set ip_repo   [file normalize [file join $repo_root \
                                       ii1 build_byte8 hls impl ip]]
}
# Core clock in MHz, given as:  -tclargs mhz 150
#
# Vivado splits a "-tclargs mhz=150" token on the '=' and delivers it as two
# separate argv entries, so the separated form is the one that actually works
# and the joined form is accepted only as a courtesy. (Same class of argument
# mangling as Vivado splitting paths on spaces -- see results/FMAX_TODO.md.)
#
# Default 100 keeps the historical project path so existing builds and scripts
# are unaffected; any other value gets its own project directory, because an
# Fmax sweep builds the same design a dozen times and would otherwise keep only
# the last one.
set core_mhz 100
for {set i 0} {$i < [llength $argv]} {incr i} {
    set a [lindex $argv $i]
    if {$a eq "mhz" && $i + 1 < [llength $argv]} {
        set core_mhz [lindex $argv [expr {$i + 1}]]
    } elseif {[regexp {^mhz=([0-9]+(?:\.[0-9]+)?)$} $a -> m]} {
        set core_mhz $m
    }
}
if {![string is double -strict $core_mhz] || $core_mhz <= 0} {
    error "bad clock '$core_mhz' -- use: -tclargs mhz 150"
}

# Implementation strategy, given as:  -tclargs strategy Performance_ExplorePostRoutePhysOpt
#
# Empty means "leave Vivado's defaults alone", which is what every build up to
# now has used and what every published number was measured with -- so omitting
# this argument reproduces those builds exactly. A named strategy gets its own
# project directory so it can never overwrite a default-strategy result.
set impl_strategy ""
for {set i 0} {$i < [llength $argv]} {incr i} {
    set a [lindex $argv $i]
    if {$a eq "strategy" && $i + 1 < [llength $argv]} {
        set impl_strategy [lindex $argv [expr {$i + 1}]]
    } elseif {[regexp {^strategy=(.+)$} $a -> s]} {
        set impl_strategy $s
    }
}

set proj_dir  [file join $hw_root build $proj_name]
if {$core_mhz != 100} {
    set proj_dir [file join $hw_root build ${proj_name}_${core_mhz}mhz]
}
if {$impl_strategy ne ""} {
    # Short tag from the strategy name so the directory stays readable.
    # Capital letters only: Performance_ExplorePostRoutePhysOpt -> peprpo.
    # The full name pushed the project's .Xil temp path past the 146-character
    # limit Vivado needs to generate dbg_hub, failing every implementation run.
    regsub -all {[^A-Z]} $impl_strategy "" _caps
    set _tag [string tolower $_caps]
    set proj_dir "${proj_dir}_$_tag"
}
puts "### Building the $core core: project $proj_name, IP from $ip_repo"

set bd_only 0
if {[lsearch -exact $argv bd_only] >= 0} { set bd_only 1 }

set force 0
if {[lsearch -exact $argv force] >= 0} { set force 1 }

# create_project -force deletes the entire project directory. If you happen to
# have the project open in the GUI while that runs, it looks like the block
# design vanished -- so refuse to do it unless asked explicitly.
if {[file exists [file join $proj_dir ${proj_name}.xpr]] && !$force} {
    puts "### A project already exists at $proj_dir"
    puts "### Close it in the GUI first, then re-run with -tclargs force to rebuild it:"
    puts "###   vivado -mode batch -source hw/scripts/build_hls_bitstream.tcl -tclargs force"
    return
}

if {![file exists [file join $ip_repo component.xml]]} {
    error "HLS IP not found at $ip_repo -- re-run C Synthesis and Export RTL in Vitis HLS first."
}

#------------------------------------------------------------------- project
file mkdir [file join $hw_root build]
create_project -force $proj_name $proj_dir -part $part

set_property ip_repo_paths $ip_repo [current_project]
update_ip_catalog -rebuild

if {[llength [get_ipdefs -quiet xilinx.com:hls:riscv_step:1.0]] == 0} {
    error "riscv_step IP is not in the catalog. Check $ip_repo."
}

#------------------------------------------------------------------- sources
add_files -norecurse [list \
    [file join $hw_root rtl hls_bram_glue.v] \
    [file join $hw_root rtl hls_bram_glue_lanes.v] \
    [file join $hw_root rtl hls_bram_glue_strb.v] \
    [file join $hw_root rtl cycle_counter.v] \
]
update_compile_order -fileset sources_1

#-------------------------------------------------------------- block design
source [file join $script_dir create_bd.tcl]
create_hls_bd $bd_name $core_id $core_mhz $lanes

set bd_file [get_files ${bd_name}.bd]
make_wrapper -files $bd_file -top
add_files -norecurse [file join $proj_dir ${proj_name}.gen sources_1 bd $bd_name hdl ${bd_name}_wrapper.v]
set_property top ${bd_name}_wrapper [current_fileset]
update_compile_order -fileset sources_1

add_files -fileset constrs_1 -norecurse [file join $hw_root constraints kcu116_hls.xdc]

puts "### Block design created and validated: $proj_dir/$proj_name.xpr"

if {$bd_only} {
    puts "### bd_only requested -- stopping before synthesis."
    return
}

#------------------------------------------------------ synthesis & implementation
launch_runs synth_1 -jobs 4
wait_on_run synth_1
if {[get_property PROGRESS [get_runs synth_1]] != "100%"} {
    error "Synthesis failed -- see $proj_dir/${proj_name}.runs/synth_1/runme.log"
}

if {$impl_strategy ne ""} {
    set_property strategy $impl_strategy [get_runs impl_1]
    puts "### impl_1 strategy: $impl_strategy"
} else {
    puts "### impl_1 strategy: Vivado default"
}
launch_runs impl_1 -to_step write_bitstream -jobs 4
wait_on_run impl_1
if {[get_property PROGRESS [get_runs impl_1]] != "100%"} {
    error "Implementation failed -- see $proj_dir/${proj_name}.runs/impl_1/runme.log"
}

open_run impl_1
set wns [get_property SLACK [get_timing_paths -delay_type max]]
set whs [get_property SLACK [get_timing_paths -delay_type min]]
puts "### Timing: WNS = $wns ns, WHS = $whs ns @ ${core_mhz} MHz"
set met [expr {($wns >= 0 && $whs >= 0) ? 1 : 0}]

# Utilisation reports go beside the project, not into a shared build/ path --
# a sweep would otherwise have every run overwrite the same two files.
report_utilization -file [file join $proj_dir post_route_util.rpt]
report_utilization -cells [get_cells -hierarchical -filter {NAME =~ *riscv_step_0*}] \
    -file [file join $proj_dir hls_core_only_util.rpt]
report_timing_summary -file [file join $proj_dir post_route_timing.rpt]

# Where the critical path lands decides whether this is a core Fmax at all. If
# it sits in the smartconnect or the BRAM controller then the number describes
# the surrounding infrastructure, not the core.
set worst [lindex [get_timing_paths -delay_type max -max_paths 1] 0]
if {$worst ne ""} {
    puts "### Critical path: [get_property STARTPOINT_PIN $worst] -> [get_property ENDPOINT_PIN $worst]"
}

set bit [file join $proj_dir ${proj_name}.runs impl_1 ${bd_name}_wrapper.bit]
puts "### Bitstream: $bit"

# One machine-readable line for scripts/fmax_sweep.ps1 to parse.
puts [format "### FMAX_RESULT core=%s requested=%s achieved=%s wns=%s whs=%s met=%d" \
          $core $core_mhz $core_mhz $wns $whs $met]

if {!$met} {
    puts "### WARNING: timing NOT met at ${core_mhz} MHz."
} else {
    puts "### BUILD_OK"
}
