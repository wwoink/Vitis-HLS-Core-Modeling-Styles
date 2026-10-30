//==============================================================================
// hls_bram_glue_strb.v
//
// Single-port write-strobe variant of hls_bram_glue_lanes_REFERENCE.v, for the
// core_strobe build (core_strobe/core.cpp with -DCFG_DMEM_IMPL=1).
//
// The core presents its data memory as ONE ap_memory port of 36-bit words:
//
//     dmem_d0[31:0]   store data, already shifted to its byte position
//     dmem_d0[35:32]  byte-write strobe, bit k enables byte k
//     dmem_q0[31:0]   load data;  dmem_q0[35:32] is returned as 0
//
// A sub-word store is therefore a single write, with no read-modify-write, and
// the Block Memory Generator does the splice through its byte-write-enable
// pins (Use_Byte_Write_Enable = true, Byte_Size = 8, WEA[3:0]) -- the same
// pins the lanes glue already drove. Because the strobe travels on the same d0
// bus as the data, it cannot land in a different clock from the data or the
// address; the lanes glue's "which lane is active" address selection is gone.
//
// HLS port names verified against the generated RTL
// (st_build_syn_strobe/hls/syn/verilog/riscv_step.v):
//     output [15:0] dmem_address0;  output dmem_ce0;  output dmem_we0;
//     output [35:0] dmem_d0;        input  [35:0] dmem_q0;
//
// HARD RULE (same class of bug the first lanes glue shipped with): any HLS
// port signal whose enable is low is driven 'bx. In the generated loop module
// dmem_d0 -- and with it the strobe field -- is 'bx on every cycle without a
// store, and dmem_address0 is 'bx on every cycle without an access. So:
//   * the BRAM write enable is dmem_d0[35:32] ONLY while dmem_we0 is high;
//   * nothing here ever looks at dmem_address0 or dmem_d0 except through a
//     term that also includes dmem_ce0 / dmem_we0.
//
// Port B of each memory belongs to the core; port A belongs to the AXI BRAM
// Controller, which is how the image is loaded and results are read back over
// JTAG. imem is read-only from the core's side, so its `we` is tied off.
//
// The BMG-side ports carry explicit X_INTERFACE_INFO attributes rather than
// relying on Vivado's name-based inference (see the reference file).
//==============================================================================

module hls_bram_glue_strb #(
    // 256 KB per memory: 65536 words of 32 bits -> 18-bit byte address.
    parameter ADDR_WIDTH = 18,
    // HTIF tohost lives at 0x80001000; the core drives the address as a word
    // index relative to 0x80000000, so that is word 0x400.
    parameter [15:0] TOHOST_WORD = 16'h0400
)(
    input  wire                   clk,
    input  wire                   rst_n,

    // ---- Run gate for the external cycle counter ----
    // Do NOT use the core's own core_active pin; HLS schedules its writes into
    // the final states, so it rises after the program has already finished
    // (see the reference glue). Watching the memory ports is independent of
    // HLS scheduling and brackets exactly the region the Ibex SoC measures:
    // first instruction fetch through the HTIF tohost write.
    input  wire                   arm,        // 1 = allow a new run to start
    output wire                   core_active,

    // ---- HLS core: instruction memory (read only) ----
    input  wire [15:0]            imem_address0,
    input  wire                   imem_ce0,
    output wire [31:0]            imem_q0,

    // ---- HLS core: data memory, one 36-bit port ----
    input  wire [15:0]            dmem_address0,
    input  wire                   dmem_ce0,
    input  wire                   dmem_we0,
    input  wire [35:0]            dmem_d0,
    output wire [35:0]            dmem_q0,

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

    // ---- instruction memory (unchanged from the reference) ----
    assign IMEM_PORTB_addr = {imem_address0, 2'b00};
    assign IMEM_PORTB_clk  = clk;
    assign IMEM_PORTB_din  = 32'h0;          // never written from this side
    assign IMEM_PORTB_en   = imem_ce0;
    assign IMEM_PORTB_rst  = 1'b0;
    assign IMEM_PORTB_we   = 4'b0000;
    assign imem_q0         = IMEM_PORTB_dout;

    // ---- data memory: one 36-bit HLS port onto one 32-bit BRAM port ----
    wire [31:0] dmem_wdata  = dmem_d0[31:0];
    wire [3:0]  dmem_strobe = dmem_d0[35:32];

    assign DMEM_PORTB_addr = {dmem_address0, 2'b00};
    assign DMEM_PORTB_clk  = clk;
    assign DMEM_PORTB_din  = dmem_wdata;
    assign DMEM_PORTB_en   = dmem_ce0;
    assign DMEM_PORTB_rst  = 1'b0;
    // The whole point of the design: the byte strobe goes straight to WEA.
    // GATED ON we0 -- dmem_d0 (and so the strobe field) is 'bx on any cycle
    // without a store; ungated it would write garbage bytes on every load.
    assign DMEM_PORTB_we   = dmem_we0 ? dmem_strobe : 4'b0000;

    // Reads: data in [31:0], strobe field reads as zero.
    assign dmem_q0 = {4'b0000, DMEM_PORTB_dout};

`ifndef SYNTHESIS
    // A write with no byte enabled is legal in the C model (a store with an
    // unsupported funct3 asserts no lane) but would be a wasted BRAM access in
    // hardware; report it so a schedule change that leaks 'bx into the strobe
    // while we0 is high is caught in simulation instead of on the board.
    always @(posedge clk) begin
        if (rst_n && dmem_ce0 && dmem_we0) begin
            if (^dmem_strobe === 1'bx || ^dmem_wdata === 1'bx || ^dmem_address0 === 1'bx) begin
                $display("[glue] FATAL: X on an active dmem write: addr=%h d0=%h", dmem_address0, dmem_d0);
                $finish;
            end
            if (dmem_strobe == 4'b0000) begin
                $display("[glue] WARNING: dmem write with strobe 0000 at word %h", dmem_address0);
            end
        end
    end
`endif

    // ---- run gate ----
    // The benchmark ends by writing an odd value to tohost, the same condition
    // the run scripts poll for. tohost is written as a full word (SW, strobe
    // 1111), and the odd bit is bit 0 of the data, which is committed only if
    // strobe bit 0 is set -- so require it, rather than assuming a word write.
    reg run_q, done_q;

    wire tohost_hit = dmem_ce0 & dmem_we0 & dmem_strobe[0] &
                      (dmem_address0 == TOHOST_WORD) & dmem_wdata[0];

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
