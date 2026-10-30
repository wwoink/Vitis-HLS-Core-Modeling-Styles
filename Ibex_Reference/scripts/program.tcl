# program.tcl -- program the KCU116 with the Ibex bitstream.
#
#   vivado -mode batch -source scripts/program.tcl
#   vivado -mode batch -source scripts/program.tcl -tclargs <path-to.bit>
#
# Vivado releases the JTAG cable when the batch run exits, so the xsdb run
# scripts can connect straight afterwards.

set script_dir [file dirname [file normalize [info script]]]
set proj_root  [file normalize [file join $script_dir ..]]

set bitfile [file join $proj_root build ibex_soc_top.bit]
if {[llength $argv] >= 1} { set bitfile [file normalize [lindex $argv 0]] }

if {![file exists $bitfile]} {
  puts "!!! Bitstream not found: $bitfile"
  puts "!!! Pass one explicitly: -tclargs ibex.bit | hls_pipelined.bit"
  return
}

open_hw_manager
connect_hw_server
open_hw_target

set dev [lindex [get_hw_devices xcku5p_0] 0]
if {$dev eq ""} {
  # Fall back to whatever UltraScale+ part is on the chain.
  set dev [lindex [get_hw_devices] 0]
}
current_hw_device $dev
refresh_hw_device -update_hw_probes false $dev

set_property PROGRAM.FILE $bitfile $dev
program_hw_devices $dev
refresh_hw_device $dev

puts "### Programmed $bitfile"
puts "### Next: xsdb run_ibex.tcl  (or run_hls.tcl for the HLS bitstream)"
puts "### On the Ibex bitstream the LEDs are, from LED0 up: clock heartbeat"
puts "### (~1.5 Hz blink), core_active, done, core_sleep. A blinking LED0 means"
puts "### the MMCM locked and the core clock is alive. The HLS bitstream drives"
puts "### no LEDs -- for that one the bus check in run_hls.tcl is the proof."
