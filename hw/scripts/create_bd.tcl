#==============================================================================
# create_bd.tcl -- block design for the pipelined HLS softcore on the KCU116.
#
# Sourced by build_hls_bitstream.tcl; expects a project to already be open with
# the HLS IP repository added. Creates a block design named $bd_name.
#
#   JTAG-to-AXI ── SmartConnect ─┬─ riscv_step  s_axi_control  @ 0x40000000
#                                ├─ axi_gpio    (cycles[63:0]) @ 0x40010000
#                                ├─ axi_bram_ctrl_imem         @ 0x80000000 256K
#                                └─ axi_bram_ctrl_dmem         @ 0xC0000000 256K
#
#   blk_mem_gen_imem  port A ← AXI BRAM controller (program load)
#                     port B ← hls_bram_glue ← riscv_step imem_* (read only)
#   blk_mem_gen_dmem  port A ← AXI BRAM controller (load + result readback)
#                     port B ← hls_bram_glue ← riscv_step dmem_* (read/write)
#
#   cycle_counter ← riscv_step core_active     → axi_gpio (true RTL cycles)
#   riscv_step start_r ← constant 1            (the run is started by ap_start
#                                               over AXI, so no button is used)
#
# imem and dmem are separate memories because the HLS core presents two
# independent single-port ap_memory interfaces. That mirrors the C testbench,
# which keeps two arrays and memcpy's the image into both -- so the loader has
# to write the program to BOTH base addresses.
#==============================================================================

proc hls_bd_vlnv {name} {
    # Pick the highest available version of an IP so this script survives a
    # Vivado upgrade instead of failing on a hardcoded version number.
    set ips [lsort -dictionary [get_ipdefs -all -filter "NAME == $name"]]
    if {[llength $ips] == 0} { error "IP not found in catalog: $name" }
    return [lindex $ips end]
}

proc create_hls_bd {bd_name {core_id 0xC0DE0001} {core_mhz 100} {lanes 0}} {

    create_bd_design $bd_name
    current_bd_design $bd_name

    #--------------------------------------------------------------- clocking
    # 300 MHz differential system clock (SYSCLK1_300) -> core clock. clk_wiz
    # solves its own MMCM, so unlike the Ibex top level any frequency in range
    # can simply be asked for; scripts/fmax_sweep.ps1 walks this.
    set clk_wiz [create_bd_cell -type ip -vlnv [hls_bd_vlnv clk_wiz] clk_wiz_0]
    set_property -dict [list \
        CONFIG.PRIM_SOURCE               {Differential_clock_capable_pin} \
        CONFIG.PRIM_IN_FREQ              {300.000} \
        CONFIG.CLKOUT1_REQUESTED_OUT_FREQ [format %.3f $core_mhz] \
        CONFIG.USE_LOCKED                {true} \
        CONFIG.USE_RESET                 {false} \
    ] $clk_wiz

    create_bd_intf_port -mode Slave \
        -vlnv xilinx.com:interface:diff_clock_rtl:1.0 sysclk_300
    set_property CONFIG.FREQ_HZ {300000000} [get_bd_intf_ports sysclk_300]
    connect_bd_intf_net [get_bd_intf_ports sysclk_300] \
                        [get_bd_intf_pins clk_wiz_0/CLK_IN1_D]

    set clk [get_bd_pins clk_wiz_0/clk_out1]

    #------------------------------------------------------------------ reset
    create_bd_port -dir I -type rst cpu_reset
    # create_bd_port -type rst defaults POLARITY to ACTIVE_LOW. Everything
    # downstream is configured from that by parameter propagation, so declaring
    # the real polarity of the pin is what actually fixes the reset -- setting
    # C_EXT_RESET_HIGH on proc_sys_reset directly does not survive
    # validate_bd_design. Left at the default, propagation produces
    # C_EXT_RESET_HIGH = 0 and the fabric is held in reset whenever the button
    # is released, which is the original bug wearing a different hat.
    set_property CONFIG.POLARITY ACTIVE_HIGH [get_bd_ports cpu_reset]

    # NO INVERTER. KCU116's CPU_RESET is active HIGH (pressed = 1) and
    # proc_sys_reset's ext_reset_in defaults to active HIGH
    # (C_EXT_RESET_HIGH = 1), so the button wires straight in.
    #
    # The original design put a NOT gate here, which double-inverted: with the
    # button released ext_reset_in read as asserted, so the entire AXI fabric --
    # including the JTAG-to-AXI master -- sat in reset forever and every address
    # read back 0. Confirmed on hardware 2026-08-21: the design only responded
    # while CPU_RESET was physically held down.
    #
    # Setting CONFIG.C_EXT_RESET_HIGH {0} to compensate does NOT work: parameter
    # propagation during validate_bd_design re-infers the polarity from the
    # connected net and puts it back to 1 (verified by reading the generated
    # .xci after a build). Removing the inverter is the fix that survives.
    #
    # RTL simulation could never catch any of this -- tb_hls_soc.sv drives
    # aresetn directly and bypasses this block entirely.
    set psr [create_bd_cell -type ip -vlnv [hls_bd_vlnv proc_sys_reset] proc_sys_reset_0]
    connect_bd_net $clk                                  [get_bd_pins proc_sys_reset_0/slowest_sync_clk]
    connect_bd_net [get_bd_ports cpu_reset]              [get_bd_pins proc_sys_reset_0/ext_reset_in]
    connect_bd_net [get_bd_pins clk_wiz_0/locked]        [get_bd_pins proc_sys_reset_0/dcm_locked]

    set aresetn [get_bd_pins proc_sys_reset_0/peripheral_aresetn]

    #----------------------------------------------------------- JTAG-to-AXI
    set jtag [create_bd_cell -type ip -vlnv [hls_bd_vlnv jtag_axi] jtag_axi_0]
    # AXI4 with bursts, so `dow -data` streams the image in rather than issuing
    # one JTAG transaction per word.
    set_property -dict [list \
        CONFIG.PROTOCOL         {0} \
        CONFIG.M_AXI_DATA_WIDTH {32} \
        CONFIG.M_HAS_BURST      {1} \
    ] $jtag
    connect_bd_net $clk     [get_bd_pins jtag_axi_0/aclk]
    connect_bd_net $aresetn [get_bd_pins jtag_axi_0/aresetn]

    set sc [create_bd_cell -type ip -vlnv [hls_bd_vlnv smartconnect] smartconnect_0]
    set_property -dict [list CONFIG.NUM_SI {1} CONFIG.NUM_MI {5}] $sc
    connect_bd_net $clk     [get_bd_pins smartconnect_0/aclk]
    connect_bd_net $aresetn [get_bd_pins smartconnect_0/aresetn]
    connect_bd_intf_net [get_bd_intf_pins jtag_axi_0/M_AXI] \
                        [get_bd_intf_pins smartconnect_0/S00_AXI]

    #-------------------------------------------------------------- the core
    set core [create_bd_cell -type ip -vlnv xilinx.com:hls:riscv_step:1.0 riscv_step_0]
    connect_bd_net $clk     [get_bd_pins riscv_step_0/ap_clk]
    connect_bd_net $aresetn [get_bd_pins riscv_step_0/ap_rst_n]
    connect_bd_intf_net [get_bd_intf_pins smartconnect_0/M00_AXI] \
                        [get_bd_intf_pins riscv_step_0/s_axi_control]

    # start_r is the core's WAIT_FOR_START gate. Tying it high means the run
    # begins when ap_start is written over AXI, so no button press is needed and
    # the whole benchmark is unattended -- matching the Ibex flow.
    set one [create_bd_cell -type ip -vlnv [hls_bd_vlnv xlconstant] const_start]
    set_property -dict [list CONFIG.CONST_WIDTH {1} CONFIG.CONST_VAL {1}] $one
    connect_bd_net [get_bd_pins const_start/dout] [get_bd_pins riscv_step_0/start_r]

    #--------------------------------------------------------------- memories
    # Two AXI BRAM controllers, each with its own Block Memory Generator. The
    # controller owns port A; port B goes to the core through hls_bram_glue.
    foreach {inst mi} {imem M02_AXI dmem M03_AXI} {
        set ctrl [create_bd_cell -type ip -vlnv [hls_bd_vlnv axi_bram_ctrl] axi_bram_ctrl_$inst]
        set_property -dict [list \
            CONFIG.DATA_WIDTH        {32} \
            CONFIG.SINGLE_PORT_BRAM  {1} \
            CONFIG.ECC_TYPE          {0} \
        ] $ctrl
        connect_bd_net $clk     [get_bd_pins axi_bram_ctrl_$inst/s_axi_aclk]
        connect_bd_net $aresetn [get_bd_pins axi_bram_ctrl_$inst/s_axi_aresetn]
        connect_bd_intf_net [get_bd_intf_pins smartconnect_0/$mi] \
                            [get_bd_intf_pins axi_bram_ctrl_$inst/S_AXI]

        # The memories are created explicitly rather than with
        # apply_bd_automation -rule bram_cntlr. That automation only creates a
        # new Block Memory Generator the first time: on the second controller it
        # silently connects to the existing memory's free port instead, which
        # would give imem and dmem one shared array and leave no port B for the
        # core. Nothing reports an error -- it just quietly builds the wrong
        # design.
        set bram [create_bd_cell -type ip -vlnv [hls_bd_vlnv blk_mem_gen] blk_mem_gen_$inst]
        set_property -dict [list \
            CONFIG.Memory_Type    {True_Dual_Port_RAM} \
            CONFIG.use_bram_block {BRAM_Controller} \
            CONFIG.Enable_B       {Use_ENB_Pin} \
            CONFIG.Use_RSTB_Pin   {false} \
            CONFIG.EN_SAFETY_CKT  {false} \
            CONFIG.Register_PortA_Output_of_Memory_Primitives {false} \
            CONFIG.Register_PortB_Output_of_Memory_Primitives {false} \
        ] $bram
        connect_bd_intf_net [get_bd_intf_pins axi_bram_ctrl_$inst/BRAM_PORTA] \
                            [get_bd_intf_pins blk_mem_gen_$inst/BRAM_PORTA]
    }

    #------------------------------------------------------------------- glue
    # The II=1 core presents its data memory as four byte-wide ports instead of
    # one 32-bit port (that is what removed the sub-word store read-modify-write
    # and took the loop to II=1), so it needs the byte-lane glue. Everything else
    # about the block design is identical.
    # lanes: 0 = one 32-bit word port (hls_bram_glue), 1 = four byte lanes
    # (hls_bram_glue_lanes), 2 = one 36-bit port whose top four bits carry the
    # byte-write strobe (hls_bram_glue_strb). Modes 0 and 2 share port names.
    set glue_ref [lindex {hls_bram_glue hls_bram_glue_lanes hls_bram_glue_strb} $lanes]
    set glue [create_bd_cell -type module -reference $glue_ref hls_bram_glue_0]
    connect_bd_net $clk     [get_bd_pins hls_bram_glue_0/clk]
    connect_bd_net $aresetn [get_bd_pins hls_bram_glue_0/rst_n]

    # Channel 1 (output): arm bit -- write 0 then 1 to start a new measurement.
    # Channel 2 (input): a hardwired core ID, so a run script can prove which
    # bitstream is actually loaded. The pipelined and algorithmic cores present
    # identical register maps, so without this there is nothing to distinguish
    # them over JTAG and results can be silently attributed to the wrong core --
    # which is exactly how a benchmark table ended up labelled with the wrong
    # implementation. Ibex has the same guard at its own ID register.
    set armgpio [create_bd_cell -type ip -vlnv [hls_bd_vlnv axi_gpio] axi_gpio_ctrl]
    set_property -dict [list \
        CONFIG.C_ALL_OUTPUTS   {1} \
        CONFIG.C_GPIO_WIDTH    {1} \
        CONFIG.C_IS_DUAL       {1} \
        CONFIG.C_ALL_INPUTS_2  {1} \
        CONFIG.C_GPIO2_WIDTH   {32} \
        CONFIG.C_DOUT_DEFAULT  {0x00000000} \
    ] $armgpio

    set idconst [create_bd_cell -type ip -vlnv [hls_bd_vlnv xlconstant] const_core_id]
    set_property -dict [list CONFIG.CONST_WIDTH {32} CONFIG.CONST_VAL $core_id] $idconst
    connect_bd_net [get_bd_pins const_core_id/dout] \
                   [get_bd_pins axi_gpio_ctrl/gpio2_io_i]
    connect_bd_net $clk     [get_bd_pins axi_gpio_ctrl/s_axi_aclk]
    connect_bd_net $aresetn [get_bd_pins axi_gpio_ctrl/s_axi_aresetn]
    connect_bd_intf_net [get_bd_intf_pins smartconnect_0/M04_AXI] \
                        [get_bd_intf_pins axi_gpio_ctrl/S_AXI]
    connect_bd_net [get_bd_pins axi_gpio_ctrl/gpio_io_o] \
                   [get_bd_pins hls_bram_glue_0/arm]

    # imem is identical either way; dmem is one word port or four byte lanes.
    set dmem_sigs {dmem_address0 dmem_ce0 dmem_we0 dmem_d0 dmem_q0}
    if {$lanes == 1} {
        set dmem_sigs {}
        foreach b {b0 b1 b2 b3} {
            foreach s {address0 ce0 we0 d0 q0} {
                lappend dmem_sigs "dmem_${b}_${s}"
            }
        }
    }
    foreach sig [concat {imem_address0 imem_ce0 imem_q0} $dmem_sigs] {
        connect_bd_net [get_bd_pins riscv_step_0/$sig] [get_bd_pins hls_bram_glue_0/$sig]
    }

    foreach {inst port} {imem IMEM_PORTB dmem DMEM_PORTB} {
        connect_bd_intf_net [get_bd_intf_pins blk_mem_gen_$inst/BRAM_PORTB] \
                            [get_bd_intf_pins hls_bram_glue_0/$port]
    }

    #--------------------------------------------------- true RTL cycle count
    # cycles_output from the core counts modeled pipeline ticks, not clocks.
    # This counter is the only source of a real number -- C-simulation and
    # co-simulation have no real-cycle reference at all.
    # The gate comes from hls_bram_glue watching the memory ports, NOT from the
    # core's own core_active pin. That pin is unusable: without `volatile` HLS
    # deletes the writes as dead stores and emits `assign core_active = 1'd0`,
    # and with `volatile` it keeps them but schedules all three into the final
    # states, so the pin rises only after the program has finished. Both were
    # observed in simulation. riscv_step_0/core_active is left unconnected.
    set cc [create_bd_cell -type module -reference cycle_counter cycle_counter_0]
    connect_bd_net $clk     [get_bd_pins cycle_counter_0/clk]
    connect_bd_net $aresetn [get_bd_pins cycle_counter_0/resetn]
    connect_bd_net [get_bd_pins hls_bram_glue_0/core_active] \
                   [get_bd_pins cycle_counter_0/core_active]

    set gpio [create_bd_cell -type ip -vlnv [hls_bd_vlnv axi_gpio] axi_gpio_cycles]
    set_property -dict [list \
        CONFIG.C_ALL_INPUTS   {1} \
        CONFIG.C_ALL_INPUTS_2 {1} \
        CONFIG.C_IS_DUAL      {1} \
        CONFIG.C_GPIO_WIDTH   {32} \
        CONFIG.C_GPIO2_WIDTH  {32} \
    ] $gpio
    connect_bd_net $clk     [get_bd_pins axi_gpio_cycles/s_axi_aclk]
    connect_bd_net $aresetn [get_bd_pins axi_gpio_cycles/s_axi_aresetn]
    connect_bd_intf_net [get_bd_intf_pins smartconnect_0/M01_AXI] \
                        [get_bd_intf_pins axi_gpio_cycles/S_AXI]

    # A 32-bit counter wraps after ~43 s at 100 MHz and a valid CoreMark run is
    # at least 10 s, so both halves are read back.
    foreach {name from to} {slice_lo 31 0 slice_hi 63 32} {
        set sl [create_bd_cell -type ip -vlnv [hls_bd_vlnv xlslice] $name]
        set_property -dict [list \
            CONFIG.DIN_WIDTH {64} CONFIG.DIN_FROM $from CONFIG.DIN_TO $to \
            CONFIG.DOUT_WIDTH {32} \
        ] $sl
        connect_bd_net [get_bd_pins cycle_counter_0/cycles] [get_bd_pins $name/Din]
    }
    connect_bd_net [get_bd_pins slice_lo/Dout] [get_bd_pins axi_gpio_cycles/gpio_io_i]
    connect_bd_net [get_bd_pins slice_hi/Dout] [get_bd_pins axi_gpio_cycles/gpio2_io_i]

    #------------------------------------------------------------ address map
    assign_bd_address

    # Pin the offsets explicitly so run_coremark.tcl's addresses stay stable
    # across rebuilds instead of moving whenever assign_bd_address reshuffles.
    set space [get_bd_addr_spaces jtag_axi_0/Data]
    foreach {pat off rng} {
        *riscv_step*     0x40000000 64K
        *gpio_cycles*    0x40010000 64K
        *gpio_ctrl*      0x40020000 64K
        *imem*           0x80000000 256K
        *dmem*           0xC0000000 256K
    } {
        set seg [get_bd_addr_segs -of_objects $space -filter "NAME =~ $pat"]
        if {[llength $seg] != 1} {
            error "address segment '$pat' matched [llength $seg] segments: $seg"
        }
        set_property range  $rng $seg
        set_property offset $off $seg
    }

    regenerate_bd_layout
    validate_bd_design
    save_bd_design

    # ---- post-validation reset check ----
    # Read the polarity back AFTER validate_bd_design, because parameter
    # propagation can silently override what was set earlier -- that is exactly
    # how the board shipped with its whole AXI fabric held in reset. Checking
    # the connection too, since the reset is only correct if BOTH the polarity
    # and the source are right.
    set psr_pol [get_property CONFIG.C_EXT_RESET_HIGH [get_bd_cells proc_sys_reset_0]]
    set psr_src [get_bd_nets -quiet -of_objects [get_bd_pins proc_sys_reset_0/ext_reset_in]]
    puts "### reset check: C_EXT_RESET_HIGH = $psr_pol, ext_reset_in driven by '$psr_src'"
    if {$psr_pol != 1} {
        error "reset polarity is $psr_pol, expected 1 -- cpu_reset is active high and must feed ext_reset_in directly"
    }
    if {[llength [get_bd_cells -quiet rst_inv]] > 0} {
        error "an inverter is present on the reset path -- that double-inverts and holds the fabric in reset"
    }
}
