#==============================================================================
# build_hls_bitstream.tcl -- Vivado project + block design + bitstream for the
# pipelined HLS softcore on the KCU116 (xcku5p-ffvb676-2-e).
#
#   vivado -mode batch -source hw/scripts/build_hls_bitstream.tcl
#   vivado -mode batch -source hw/scripts/build_hls_bitstream.tcl -tclargs bd_only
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
# imem/dmem ap_memory, 16-bit word addresses, 1-bit dmem_we0, the same
# s_axi_control map -- so the block design is the same for both and only the IP
# repository changes. Select with -tclargs: "algorithmic" (default: pipelined).
set core "pipelined"
if {[lsearch -exact $argv algorithmic] >= 0} { set core "algorithmic" }

if {$core eq "algorithmic"} {
    set proj_name algo_kcu116
    set core_id   0xC0DE0002
    set bd_name   algo_soc
    set ip_repo   [file normalize [file join $repo_root .. Algorithmic_Core \
                                       hls_algo_build hls impl ip]]
} else {
    set proj_name hls_kcu116
    set core_id   0xC0DE0001
    set bd_name   hls_soc
    set ip_repo   [file join $repo_root Pipelined_Core hls impl ip]
}
set proj_dir  [file join $hw_root build $proj_name]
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
    [file join $hw_root rtl cycle_counter.v] \
]
update_compile_order -fileset sources_1

#-------------------------------------------------------------- block design
source [file join $script_dir create_bd.tcl]
create_hls_bd $bd_name $core_id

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
launch_runs synth_1 -jobs 8
wait_on_run synth_1
if {[get_property PROGRESS [get_runs synth_1]] != "100%"} {
    error "Synthesis failed -- see $proj_dir/${proj_name}.runs/synth_1/runme.log"
}

launch_runs impl_1 -to_step write_bitstream -jobs 8
wait_on_run impl_1
if {[get_property PROGRESS [get_runs impl_1]] != "100%"} {
    error "Implementation failed -- see $proj_dir/${proj_name}.runs/impl_1/runme.log"
}

open_run impl_1
set wns [get_property SLACK [get_timing_paths -delay_type max]]
set whs [get_property SLACK [get_timing_paths -delay_type min]]
puts "### Timing: WNS = $wns ns, WHS = $whs ns @ 100 MHz"

report_utilization -file [file join $hw_root build post_route_util.rpt]
report_utilization -cells [get_cells -hierarchical -filter {NAME =~ *riscv_step_0*}] \
    -file [file join $hw_root build hls_core_only_util.rpt]

set bit [file join $proj_dir ${proj_name}.runs impl_1 ${bd_name}_wrapper.bit]
puts "### Bitstream: $bit"
if {$wns < 0 || $whs < 0} {
    puts "### WARNING: timing NOT met."
} else {
    puts "### BUILD_OK"
}
