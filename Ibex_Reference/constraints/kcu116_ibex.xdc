# kcu116_ibex.xdc -- pin and timing constraints for ibex_soc_top on the
# AMD Kintex UltraScale+ KCU116 Evaluation Kit (xcku5p-ffvb676-2-e).
#
# Pin locations and I/O standards are taken from the official KCU116 board
# definition (XilinxBoardStore boards/Xilinx/kcu116/1.5/part0_pins.xml), so this
# file does not need Vivado board files to be installed.
#
# Only three board resources are used: the 300 MHz system clock, the CPU_RESET
# push button and the eight LEDs. Everything else -- loading the program,
# starting the core, reading results -- goes over JTAG, so there is nothing to
# wire up by hand in the lab.

set_property CFGBVS GND        [current_design]
set_property CONFIG_VOLTAGE 1.8 [current_design]

# --------------------------------------------------------------------------
# 300 MHz differential system clock (SYSCLK1_300)
# --------------------------------------------------------------------------
set_property -dict {PACKAGE_PIN K22 IOSTANDARD DIFF_SSTL12} [get_ports sysclk_300_p]
set_property -dict {PACKAGE_PIN K23 IOSTANDARD DIFF_SSTL12} [get_ports sysclk_300_n]

create_clock -period 3.333 -name sysclk_300 [get_ports sysclk_300_p]

# --------------------------------------------------------------------------
# CPU_RESET push button (active high on this board)
# --------------------------------------------------------------------------
set_property -dict {PACKAGE_PIN B9 IOSTANDARD LVCMOS33} [get_ports cpu_reset]

# --------------------------------------------------------------------------
# User LEDs -- GPIO_LED_0_LS .. GPIO_LED_7_LS
#   [0] core-clock heartbeat   [1] core_active   [2] done   [3] core asleep
#   [7:4] software-writable via the LEDS control register
# --------------------------------------------------------------------------
set_property -dict {PACKAGE_PIN C9  IOSTANDARD LVCMOS33} [get_ports {led[0]}]
set_property -dict {PACKAGE_PIN D9  IOSTANDARD LVCMOS33} [get_ports {led[1]}]
set_property -dict {PACKAGE_PIN E10 IOSTANDARD LVCMOS33} [get_ports {led[2]}]
set_property -dict {PACKAGE_PIN E11 IOSTANDARD LVCMOS33} [get_ports {led[3]}]
set_property -dict {PACKAGE_PIN F9  IOSTANDARD LVCMOS33} [get_ports {led[4]}]
set_property -dict {PACKAGE_PIN F10 IOSTANDARD LVCMOS33} [get_ports {led[5]}]
set_property -dict {PACKAGE_PIN G9  IOSTANDARD LVCMOS33} [get_ports {led[6]}]
set_property -dict {PACKAGE_PIN G10 IOSTANDARD LVCMOS33} [get_ports {led[7]}]

# --------------------------------------------------------------------------
# Asynchronous I/O -- the button is debounced by the reset synchroniser and the
# LEDs are only ever looked at by a human.
# --------------------------------------------------------------------------
set_false_path -from [get_ports cpu_reset]
set_false_path -to   [get_ports {led[*]}]
