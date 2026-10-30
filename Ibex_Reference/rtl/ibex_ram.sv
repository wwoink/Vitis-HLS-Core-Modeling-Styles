// ibex_ram.sv -- 256 KB true-dual-port on-chip RAM for the KCU116 Ibex SoC.
//
// Port A serves instruction fetch, port B serves data (Ibex data port, or the
// JTAG-to-AXI host while the core is idle). This is deliberately the same
// memory model the HLS softcore gets from its two `ap_memory` interfaces:
// one cycle of latency, no cache, no wait states, both ports on the same
// physical BRAM array. Neither core gets a memory-system advantage.
//
// MemInitFile takes an XPM-style hex image (one 32-bit word per line, word 0 at
// RamBase). Leave it as "none" to load the program over JTAG instead; the
// simulation testbench sets it to preload CoreMark.

module ibex_ram
  import ibex_soc_pkg::*;
#(
  parameter string MemInitFile = "none"
) (
  input  logic       clk_i,
  input  logic       rst_ni,

  // Port A -- instruction fetch (read only)
  input  sbus_req_t  a_req_i,
  output sbus_rsp_t  a_rsp_o,

  // Port B -- data (already arbitrated)
  input  sbus_req_t  b_req_i,
  output sbus_rsp_t  b_rsp_o
);

  logic [RamAddrWidth-1:0] a_idx, b_idx;
  logic [31:0]             a_dout, b_dout;

  assign a_idx = a_req_i.addr[RamAddrWidth+1:2];
  assign b_idx = b_req_i.addr[RamAddrWidth+1:2];

  // The RAM never stalls, so a request is granted the cycle it is presented.
  assign a_rsp_o.gnt = a_req_i.req;
  assign b_rsp_o.gnt = b_req_i.req;

  assign a_rsp_o.rdata = a_dout;
  assign b_rsp_o.rdata = b_dout;

  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) begin
      a_rsp_o.rvalid <= 1'b0;
      b_rsp_o.rvalid <= 1'b0;
    end else begin
      a_rsp_o.rvalid <= a_req_i.req;
      b_rsp_o.rvalid <= b_req_i.req;
    end
  end

  xpm_memory_tdpram #(
    .ADDR_WIDTH_A        (RamAddrWidth),
    .ADDR_WIDTH_B        (RamAddrWidth),
    .AUTO_SLEEP_TIME     (0),
    .BYTE_WRITE_WIDTH_A  (8),
    .BYTE_WRITE_WIDTH_B  (8),
    .CLOCKING_MODE       ("common_clock"),
    .ECC_MODE            ("no_ecc"),
    .MEMORY_INIT_FILE    (MemInitFile),
    .MEMORY_PRIMITIVE    ("block"),
    .MEMORY_SIZE         (RamWords * 32),
    .MESSAGE_CONTROL     (0),
    .READ_DATA_WIDTH_A   (32),
    .READ_DATA_WIDTH_B   (32),
    .READ_LATENCY_A      (1),
    .READ_LATENCY_B      (1),
    .READ_RESET_VALUE_A  ("0"),
    .READ_RESET_VALUE_B  ("0"),
    .RST_MODE_A          ("SYNC"),
    .RST_MODE_B          ("SYNC"),
    .SIM_ASSERT_CHK      (0),
    .USE_MEM_INIT        (1),
    .WRITE_DATA_WIDTH_A  (32),
    .WRITE_DATA_WIDTH_B  (32),
    .WRITE_MODE_A        ("read_first"),
    .WRITE_MODE_B        ("read_first")
  ) u_ram (
    .clka           (clk_i),
    .clkb           (clk_i),
    .rsta           (1'b0),
    .rstb           (1'b0),
    .ena            (a_req_i.req),
    .enb            (b_req_i.req),
    .addra          (a_idx),
    .addrb          (b_idx),
    .dina           (32'h0),
    .dinb           (b_req_i.wdata),
    .wea            (4'h0),                                  // port A is read-only
    .web            (b_req_i.we ? b_req_i.be : 4'h0),
    .douta          (a_dout),
    .doutb          (b_dout),
    .regcea         (1'b1),
    .regceb         (1'b1),
    .injectsbiterra (1'b0),
    .injectdbiterra (1'b0),
    .injectsbiterrb (1'b0),
    .injectdbiterrb (1'b0),
    .sleep          (1'b0),
    .sbiterra       (),
    .dbiterra       (),
    .sbiterrb       (),
    .dbiterrb       ()
  );

endmodule
