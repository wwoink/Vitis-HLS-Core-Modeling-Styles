// prim_clock_gating.sv -- UltraScale+ replacement for the vendored Xilinx cell.
//
// lowRISC's prim_xilinx/rtl/prim_clock_gating.sv hardcodes BUFGCE's
// SIM_DEVICE to "7SERIES", which Vivado rejects for xcku5p (Netlist 29-345:
// "Failure to set the SIM_DEVICE appropriately will prevent bitstream
// generation"). This drop-in replacement sets the right device family and drops
// the BUFHCE branch, which does not exist on UltraScale+ at all. Keeping it
// here rather than editing the clone means `git -C ibex status` stays clean and
// the pinned commit is exactly upstream.
//
// Ibex uses this cell only to gate the core clock while sleeping in WFI, which
// the CoreMark image never executes.

module prim_clock_gating #(
  parameter bit NoFpgaGate    = 1'b0,
  parameter bit FpgaBufGlobal = 1'b1  // unused: UltraScale+ has no BUFHCE
) (
  input        clk_i,
  input        en_i,
  input        test_en_i,
  output logic clk_o
);

  if (NoFpgaGate) begin : gen_no_gate
    assign clk_o = clk_i;
  end else begin : gen_gate
    BUFGCE #(
      .SIM_DEVICE ("ULTRASCALE_PLUS")
    ) u_bufgce (
      .I  (clk_i),
      .CE (en_i | test_en_i),
      .O  (clk_o)
    );
  end

endmodule
