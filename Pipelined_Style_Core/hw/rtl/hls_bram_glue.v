//==============================================================================
// hls_bram_glue.v
//
// Adapts the HLS core's two `ap_memory` ports to Block Memory Generator ports.
// Three things do not line up, which is why this module has to exist:
//
//   1. ADDRESSING. HLS drives a 16-bit *word* index (0..65535). A Block Memory
//      Generator port fed from an AXI BRAM Controller is *byte* addressed, so
//      the index has to be shifted up by two: {addr, 2'b00} -> 18 bits for
//      256 KB. Connecting them directly would put every access at a quarter of
//      its intended address.
//
//   2. WRITE ENABLES. HLS emits a single `we0` because the C code writes whole
//      uint32_t words (sub-word stores are done as read-modify-write inside the
//      core). The BMG is configured for byte writes to suit the AXI side, so
//      that one bit has to be replicated to all four lanes.
//
//   3. ENABLE / RESET. HLS drives `ce0`; the BMG wants `en`, and its `rst` is
//      unused here (a BRAM needs no reset, and asserting it would only corrupt
//      the output register).
//
// Port B of each memory belongs to the core; port A belongs to the AXI BRAM
// Controller, which is how the program image gets loaded and how results are
// read back over JTAG. imem is read-only from the core's side -- HLS emits no
// write port for it -- so its `we` is tied off.
//
// The BMG-side ports carry explicit X_INTERFACE_INFO attributes rather than
// relying on Vivado's name-based inference. Left to itself, inference grabs
// IMEM_PORTB_clk as a standalone clock interface and never forms the bram
// interface at all, so the block design has nothing to connect to.
//==============================================================================

module hls_bram_glue #(
    // 256 KB per memory: 65536 words of 32 bits -> 18-bit byte address.
    parameter ADDR_WIDTH = 18,
    // HTIF tohost lives at 0x80001000; the core drives dmem_address0 as a word
    // index relative to 0x80000000, so that is word 0x400.
    parameter [15:0] TOHOST_WORD = 16'h0400
)(
    input  wire                   clk,
    input  wire                   rst_n,

    // ---- Run gate for the external cycle counter ----
    // Do NOT use the core's own core_active pin. Even declared volatile, HLS
    // only guarantees the *order* of volatile accesses, not their placement
    // relative to non-volatile work -- it schedules all three writes into the
    // final states, so the pin rises after the program has already finished.
    // (Without volatile it is worse: the writes are dead stores and the whole
    // port gets constant-folded to `assign core_active = 1'd0`.)
    //
    // Watching the memory ports instead is independent of HLS scheduling, and
    // brackets exactly the same region the Ibex SoC measures: first instruction
    // fetch through the HTIF tohost write.
    input  wire                   arm,        // 1 = allow a new run to start
    output wire                   core_active,

    // ---- HLS core: instruction memory (read only) ----
    input  wire [15:0]            imem_address0,
    input  wire                   imem_ce0,
    output wire [31:0]            imem_q0,

    // ---- HLS core: data memory (read / write) ----
    input  wire [15:0]            dmem_address0,
    input  wire                   dmem_ce0,
    input  wire                   dmem_we0,
    input  wire [31:0]            dmem_d0,
    output wire [31:0]            dmem_q0,

    // ---- Block Memory Generator: instruction memory, port B ----
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 IMEM_PORTB ADDR" *)
    output wire [ADDR_WIDTH-1:0]  IMEM_PORTB_addr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 IMEM_PORTB CLK" *)
    (* X_INTERFACE_PARAMETER = "MASTER_TYPE BRAM_CTRL, MEM_SIZE 262144, MEM_WIDTH 32, MEM_ECC NONE, READ_WRITE_MODE READ_WRITE" *)
    output wire                   IMEM_PORTB_clk,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 IMEM_PORTB DIN" *)
    output wire [31:0]            IMEM_PORTB_din,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 IMEM_PORTB DOUT" *)
    input  wire [31:0]            IMEM_PORTB_dout,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 IMEM_PORTB EN" *)
    output wire                   IMEM_PORTB_en,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 IMEM_PORTB RST" *)
    output wire                   IMEM_PORTB_rst,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 IMEM_PORTB WE" *)
    output wire [3:0]             IMEM_PORTB_we,

    // ---- Block Memory Generator: data memory, port B ----
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 DMEM_PORTB ADDR" *)
    output wire [ADDR_WIDTH-1:0]  DMEM_PORTB_addr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 DMEM_PORTB CLK" *)
    (* X_INTERFACE_PARAMETER = "MASTER_TYPE BRAM_CTRL, MEM_SIZE 262144, MEM_WIDTH 32, MEM_ECC NONE, READ_WRITE_MODE READ_WRITE" *)
    output wire                   DMEM_PORTB_clk,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 DMEM_PORTB DIN" *)
    output wire [31:0]            DMEM_PORTB_din,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 DMEM_PORTB DOUT" *)
    input  wire [31:0]            DMEM_PORTB_dout,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 DMEM_PORTB EN" *)
    output wire                   DMEM_PORTB_en,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 DMEM_PORTB RST" *)
    output wire                   DMEM_PORTB_rst,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 DMEM_PORTB WE" *)
    output wire [3:0]             DMEM_PORTB_we
);

    // ---- instruction memory ----
    assign IMEM_PORTB_addr = {imem_address0, 2'b00};
    assign IMEM_PORTB_clk  = clk;
    assign IMEM_PORTB_din  = 32'h0;          // never written from this side
    assign IMEM_PORTB_en   = imem_ce0;
    assign IMEM_PORTB_rst  = 1'b0;
    assign IMEM_PORTB_we   = 4'b0000;
    assign imem_q0         = IMEM_PORTB_dout;

    // ---- data memory ----
    assign DMEM_PORTB_addr = {dmem_address0, 2'b00};
    assign DMEM_PORTB_clk  = clk;
    assign DMEM_PORTB_din  = dmem_d0;
    assign DMEM_PORTB_en   = dmem_ce0;
    assign DMEM_PORTB_rst  = 1'b0;
    assign DMEM_PORTB_we   = {4{dmem_we0}};
    assign dmem_q0         = DMEM_PORTB_dout;

    // ---- run gate ----
    // The benchmark ends by writing an odd value to tohost, the same condition
    // the run scripts poll for. Catching it here stops the counter on the exact
    // cycle the program finishes.
    reg run_q, done_q;

    wire tohost_hit = dmem_ce0 & dmem_we0 &
                      (dmem_address0 == TOHOST_WORD) & dmem_d0[0];

    always @(posedge clk) begin
        if (!rst_n || !arm) begin
            run_q  <= 1'b0;
            done_q <= 1'b0;
        end else if (tohost_hit) begin
            run_q  <= 1'b0;
            done_q <= 1'b1;
        end else if (imem_ce0 && !done_q) begin
            // First instruction fetch: the core is executing.
            run_q  <= 1'b1;
        end
    end

    assign core_active = run_q;

endmodule
