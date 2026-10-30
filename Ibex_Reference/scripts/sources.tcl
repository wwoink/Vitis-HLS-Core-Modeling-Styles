# sources.tcl -- source file list for the KCU116 Ibex comparison SoC.
#
# Sourced by build_bitstream.tcl and by the simulation script. Sets:
#   $ibex_srcs  - lowRISC Ibex RTL + the prim cells it needs (Xilinx flavour)
#   $soc_srcs   - the SoC written for this project
#   $inc_dirs   - include directories for the prim_assert / prim_util headers
#
# Ibex is pinned to lowRISC/ibex commit 7b5df75a041affe56e8c235260f98a09b3319008
# (master, 2026-08-11). There are no modern Ibex release tags, so the commit is
# the pin; see README.md.

set ibex_root [file normalize [file join [file dirname [info script]] .. ibex]]
set soc_root  [file normalize [file join [file dirname [info script]] .. rtl]]

set prim         $ibex_root/vendor/lowrisc_ip/ip/prim/rtl
set prim_generic $ibex_root/vendor/lowrisc_ip/ip/prim_generic/rtl
set prim_xilinx  $ibex_root/vendor/lowrisc_ip/ip/prim_xilinx/rtl
set ibex_rtl     $ibex_root/rtl

set dv_utils $ibex_root/vendor/lowrisc_ip/dv/sv/dv_utils

set inc_dirs [list $prim $prim_generic $prim_xilinx $ibex_rtl $dv_utils]

# Packages and primitives. prim_ram_1p comes from the Xilinx flavour; the
# generic one is deliberately left out so there is no duplicate module.
set ibex_srcs [list \
  $prim/prim_util_pkg.sv \
  $prim/prim_secded_pkg.sv \
  $prim/prim_mubi_pkg.sv \
  $prim/prim_cipher_pkg.sv \
  $prim/prim_count_pkg.sv \
  $prim_generic/prim_ram_1p_pkg.sv \
  $prim_xilinx/prim_xilinx_pkg.sv \
  $prim/prim_assert.sv \
  $prim_xilinx/prim_and2.sv \
  $prim_xilinx/prim_buf.sv \
  $prim_xilinx/prim_clock_buf.sv \
  $soc_root/prim_clock_gating.sv \
  $prim_xilinx/prim_clock_mux2.sv \
  $prim_xilinx/prim_flop.sv \
  $prim_xilinx/prim_flop_en.sv \
  $prim_xilinx/prim_xor2.sv \
  $prim_xilinx/prim_xnor2.sv \
  $prim_xilinx/prim_ram_1p.sv \
  $prim/prim_sec_anchor_buf.sv \
  $prim/prim_sec_anchor_flop.sv \
  $prim/prim_count.sv \
  $prim/prim_onehot_check.sv \
  $prim/prim_onehot_enc.sv \
  $prim/prim_onehot_mux.sv \
  $prim/prim_lfsr.sv \
  $prim/prim_fifo_sync_cnt.sv \
  $prim/prim_fifo_sync.sv \
  $prim/prim_subst_perm.sv \
  $prim/prim_prince.sv \
  $prim/prim_secded_inv_39_32_enc.sv \
  $prim/prim_secded_inv_39_32_dec.sv \
  $prim/prim_secded_inv_28_22_enc.sv \
  $prim/prim_secded_inv_28_22_dec.sv \
  $prim/prim_ram_1p_adv.sv \
  $prim/prim_ram_1p_scr.sv \
  $ibex_rtl/ibex_pkg.sv \
  $ibex_rtl/ibex_tracer_pkg.sv \
  $ibex_rtl/ibex_alu.sv \
  $ibex_rtl/ibex_branch_predict.sv \
  $ibex_rtl/ibex_compressed_decoder.sv \
  $ibex_rtl/ibex_controller.sv \
  $ibex_rtl/ibex_counter.sv \
  $ibex_rtl/ibex_csr.sv \
  $ibex_rtl/ibex_cs_registers.sv \
  $ibex_rtl/ibex_decoder.sv \
  $ibex_rtl/ibex_dummy_instr.sv \
  $ibex_rtl/ibex_ex_block.sv \
  $ibex_rtl/ibex_fetch_fifo.sv \
  $ibex_rtl/ibex_icache.sv \
  $ibex_rtl/ibex_id_stage.sv \
  $ibex_rtl/ibex_if_stage.sv \
  $ibex_rtl/ibex_load_store_unit.sv \
  $ibex_rtl/ibex_multdiv_fast.sv \
  $ibex_rtl/ibex_multdiv_slow.sv \
  $ibex_rtl/ibex_pmp.sv \
  $ibex_rtl/ibex_prefetch_buffer.sv \
  $ibex_rtl/ibex_register_file_ff.sv \
  $ibex_rtl/ibex_register_file_fpga.sv \
  $ibex_rtl/ibex_register_file_latch.sv \
  $ibex_rtl/ibex_wb_stage.sv \
  $ibex_rtl/ibex_core.sv \
  $ibex_rtl/ibex_top.sv \
]

set soc_srcs [list \
  $soc_root/cycle_counter.v \
  $soc_root/ibex_soc_pkg.sv \
  $soc_root/ibex_soc_ctrl.sv \
  $soc_root/ibex_ram.sv \
  $soc_root/ibex_axi_slave.sv \
  $soc_root/ibex_soc.sv \
]

set top_srcs [list \
  $soc_root/ibex_soc_top.sv \
]
