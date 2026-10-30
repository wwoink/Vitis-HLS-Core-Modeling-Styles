//==============================================================================
// hls_bram_glue_lanes.v
//
// Byte-lane variant of hls_bram_glue.v, for the II=1 core
// (ii1/pipelined_core_bytelane.cpp).
//
// The II=1 core presents its data memory as FOUR byte-wide ap_memory ports
// sharing one word index, rather than a single 32-bit port. That is what removed
// the sub-word store's read-modify-write and took the loop from II=2 to II=1 --
// a store now asserts only the lanes it writes and never reads the old word.
//
// This module is deliberately a near-copy of hls_bram_glue.v rather than a
// parameterisation of it: the two cores have genuinely different port lists, and
// one module trying to serve both would need generate blocks around every
// assignment for no benefit. Everything except the dmem section is identical,
// including the run gate, and any fix to one should be mirrored to the other.
//
// The four differences from the word-port version:
//
//   1. ADDRESS. All ACTIVE lanes carry the same word index, but an INACTIVE
//      lane's address is driven 'bx by HLS. The address must therefore be
//      selected from a lane whose ce0 is asserted -- taking lane 0's
//      unconditionally corrupts every sub-word store that does not touch byte 0.
//
//   2. WRITE ENABLES. This is the whole point. The BMG's 4-bit byte-write
//      enable was already there and was previously driven as {4{dmem_we0}},
//      because the C code only ever wrote whole words. Now each lane drives its
//      own bit, so SB writes one lane and SH writes two.
//
//   3. DATA IN. The four 8-bit lane outputs concatenate into the 32-bit BMG
//      din, little-endian: lane 0 is the least significant byte.
//
//   4. DATA OUT. The 32-bit BMG dout splits back into the four 8-bit lane
//      inputs. A word load reads all four lanes in the same cycle; they are
//      separate ap_memory ports to HLS, so there is no port conflict.
//
// Port B of each memory belongs to the core; port A belongs to the AXI BRAM
// Controller, which is how the image is loaded and results are read back over
// JTAG. imem is read-only from the core's side, so its `we` is tied off.
//
// The BMG-side ports carry explicit X_INTERFACE_INFO attributes rather than
// relying on Vivado's name-based inference. Left to itself, inference grabs
// IMEM_PORTB_clk as a standalone clock interface and never forms the bram
// interface at all, so the block design has nothing to connect to.
//==============================================================================

module hls_bram_glue_lanes #(
    // 256 KB per memory: 65536 words of 32 bits -> 18-bit byte address.
    parameter ADDR_WIDTH = 18,
    // HTIF tohost lives at 0x80001000; the core drives the lane address as a
    // word index relative to 0x80000000, so that is word 0x400.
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

    // ---- HLS core: data memory, four byte lanes sharing a word index ----
    input  wire [15:0]            dmem_b0_address0,
    input  wire                   dmem_b0_ce0,
    input  wire                   dmem_b0_we0,
    input  wire [7:0]             dmem_b0_d0,
    output wire [7:0]             dmem_b0_q0,

    input  wire [15:0]            dmem_b1_address0,
    input  wire                   dmem_b1_ce0,
    input  wire                   dmem_b1_we0,
    input  wire [7:0]             dmem_b1_d0,
    output wire [7:0]             dmem_b1_q0,

    input  wire [15:0]            dmem_b2_address0,
    input  wire                   dmem_b2_ce0,
    input  wire                   dmem_b2_we0,
    input  wire [7:0]             dmem_b2_d0,
    output wire [7:0]             dmem_b2_q0,

    input  wire [15:0]            dmem_b3_address0,
    input  wire                   dmem_b3_ce0,
    input  wire                   dmem_b3_we0,
    input  wire [7:0]             dmem_b3_d0,
    output wire [7:0]             dmem_b3_q0,

    // ---- Block Memory Generator: instruction memory, port B ----
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 IMEM_PORTB ADDR" *)
    output wire [ADDR_WIDTH-1:0]  IMEM_PORTB_addr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:bram:1.0 IMEM_PORTB CLK" *)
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

    // ---- data memory: four byte lanes onto one 32-bit BRAM port ----
    //
    // The address MUST come from a lane that is actually active. HLS drives an
    // inactive lane's address as 'bx (see riscv_step_..._INSTRUCTION_LOOP.v:
    // "dmem_b0_address0_local = 'bx;"), so taking b0's address unconditionally
    // sends the write to a garbage address whenever byte 0 is not part of the
    // access -- an SB to offset 1, 2 or 3, for instance.
    //
    // That bug shipped in the first version of this file and cost a hardware
    // debug cycle: word-dominated benchmarks passed, and dhrystone hung, because
    // dhrystone is the string-heavy one that does byte stores at every offset.
    // All ACTIVE lanes do share the same word index, so any active one serves.
    wire [15:0] dmem_addr_sel = dmem_b0_ce0 ? dmem_b0_address0 :
                                dmem_b1_ce0 ? dmem_b1_address0 :
                                dmem_b2_ce0 ? dmem_b2_address0 :
                                              dmem_b3_address0;

    assign DMEM_PORTB_addr = {dmem_addr_sel, 2'b00};
    assign DMEM_PORTB_clk  = clk;
    assign DMEM_PORTB_din  = {dmem_b3_d0, dmem_b2_d0, dmem_b1_d0, dmem_b0_d0};
    assign DMEM_PORTB_en   = dmem_b0_ce0 | dmem_b1_ce0 | dmem_b2_ce0 | dmem_b3_ce0;
    assign DMEM_PORTB_rst  = 1'b0;
    // The per-lane write enables -- the change that makes II=1 possible.
    assign DMEM_PORTB_we   = {dmem_b3_we0, dmem_b2_we0, dmem_b1_we0, dmem_b0_we0};

    assign dmem_b0_q0 = DMEM_PORTB_dout[7:0];
    assign dmem_b1_q0 = DMEM_PORTB_dout[15:8];
    assign dmem_b2_q0 = DMEM_PORTB_dout[23:16];
    assign dmem_b3_q0 = DMEM_PORTB_dout[31:24];

`ifndef SYNTHESIS
    // All ACTIVE lanes must agree on the word index -- that is what makes a
    // single BRAM address legal. Compare against the selected address rather
    // than against lane 0, whose address is 'bx whenever lane 0 is idle.
    always @(posedge clk) begin
        if (rst_n && (dmem_b0_ce0 | dmem_b1_ce0 | dmem_b2_ce0 | dmem_b3_ce0)) begin
            if ((dmem_b0_ce0 && dmem_b0_address0 !== dmem_addr_sel) ||
                (dmem_b1_ce0 && dmem_b1_address0 !== dmem_addr_sel) ||
                (dmem_b2_ce0 && dmem_b2_address0 !== dmem_addr_sel) ||
                (dmem_b3_ce0 && dmem_b3_address0 !== dmem_addr_sel)) begin
                $display("[glue] FATAL: active dmem lanes disagree on address: ce=%b%b%b%b addr=%h %h %h %h",
                         dmem_b3_ce0, dmem_b2_ce0, dmem_b1_ce0, dmem_b0_ce0,
                         dmem_b0_address0, dmem_b1_address0,
                         dmem_b2_address0, dmem_b3_address0);
                $finish;
            end
        end
    end
`endif

    // ---- run gate ----
    // The benchmark ends by writing an odd value to tohost, the same condition
    // the run scripts poll for. Catching it here stops the counter on the exact
    // cycle the program finishes. tohost is written as a full word, and byte
    // lane 0 holds the least significant byte, so lane 0 carries the odd bit.
    reg run_q, done_q;

    wire tohost_hit = dmem_b0_ce0 & dmem_b0_we0 &
                      (dmem_b0_address0 == TOHOST_WORD) & dmem_b0_d0[0];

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
