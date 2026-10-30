# kcu116_hls.xdc -- pin and timing constraints for the pipelined HLS softcore
# on the AMD Kintex UltraScale+ KCU116 Evaluation Kit (xcku5p-ffvb676-2-e).
#
# Pin locations come from the official KCU116 board definition
# (XilinxBoardStore boards/Xilinx/kcu116/1.5/part0_pins.xml), so Vivado board
# files do not need to be installed.
#
# Only the 300 MHz system clock and the CPU_RESET button are used. The program
# is loaded, the core is started and the results are read entirely over JTAG,
# so nothing else has to be wired up in the lab.
#
# Port names follow the block design wrapper: the diff_clock_rtl interface port
# `sysclk_300` becomes sysclk_300_clk_p / sysclk_300_clk_n.

set_property CFGBVS GND         [current_design]
set_property CONFIG_VOLTAGE 1.8 [current_design]

# --------------------------------------------------------------------------
# 300 MHz differential system clock (SYSCLK1_300)
# --------------------------------------------------------------------------
set_property -dict {PACKAGE_PIN K22 IOSTANDARD DIFF_SSTL12} [get_ports sysclk_300_clk_p]
set_property -dict {PACKAGE_PIN K23 IOSTANDARD DIFF_SSTL12} [get_ports sysclk_300_clk_n]

create_clock -period 3.333 -name sysclk_300 [get_ports sysclk_300_clk_p]

# --------------------------------------------------------------------------
# CPU_RESET push button (active high on this board; inverted in the block
# design before it reaches proc_sys_reset)
# --------------------------------------------------------------------------
set_property -dict {PACKAGE_PIN B9 IOSTANDARD LVCMOS33} [get_ports cpu_reset]
set_false_path -from [get_ports cpu_reset]
