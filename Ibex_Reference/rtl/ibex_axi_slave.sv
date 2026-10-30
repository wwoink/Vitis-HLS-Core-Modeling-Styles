// ibex_axi_slave.sv -- AXI4 slave bridge for the JTAG-to-AXI master.
//
// Converts AXI4 (INCR bursts, 32-bit data) into the SoC's simple req/gnt/rvalid
// bus, so XSCT can `dow -data` the program image into the on-chip RAM and read
// results back exactly the way run_coremark.tcl already does for the HLS core.
// One transaction is outstanding at a time -- JTAG is the bottleneck by orders
// of magnitude, so there is nothing to gain from pipelining here.

module ibex_axi_slave
  import ibex_soc_pkg::*;
#(
  parameter int unsigned IdWidth = 1
) (
  input  logic                clk_i,
  input  logic                rst_ni,

  // ---- AXI4 slave ----
  input  logic [IdWidth-1:0]  s_axi_awid,
  input  logic [31:0]         s_axi_awaddr,
  input  logic [7:0]          s_axi_awlen,
  input  logic [2:0]          s_axi_awsize,
  input  logic [1:0]          s_axi_awburst,
  input  logic                s_axi_awvalid,
  output logic                s_axi_awready,

  input  logic [31:0]         s_axi_wdata,
  input  logic [3:0]          s_axi_wstrb,
  input  logic                s_axi_wlast,
  input  logic                s_axi_wvalid,
  output logic                s_axi_wready,

  output logic [IdWidth-1:0]  s_axi_bid,
  output logic [1:0]          s_axi_bresp,
  output logic                s_axi_bvalid,
  input  logic                s_axi_bready,

  input  logic [IdWidth-1:0]  s_axi_arid,
  input  logic [31:0]         s_axi_araddr,
  input  logic [7:0]          s_axi_arlen,
  input  logic [2:0]          s_axi_arsize,
  input  logic [1:0]          s_axi_arburst,
  input  logic                s_axi_arvalid,
  output logic                s_axi_arready,

  output logic [IdWidth-1:0]  s_axi_rid,
  output logic [31:0]         s_axi_rdata,
  output logic [1:0]          s_axi_rresp,
  output logic                s_axi_rlast,
  output logic                s_axi_rvalid,
  input  logic                s_axi_rready,

  // ---- Simple bus master ----
  output sbus_req_t           sbus_req_o,
  input  sbus_rsp_t           sbus_rsp_i
);

  typedef enum logic [1:0] { W_IDLE, W_DATA, W_RESP } wstate_e;
  typedef enum logic [1:0] { R_IDLE, R_REQ, R_WAIT, R_RESP } rstate_e;

  wstate_e     wstate_q;
  rstate_e     rstate_q;

  logic [31:0] waddr_q, raddr_q;
  logic [7:0]  rcnt_q;
  logic [2:0]  wsize_q, rsize_q;
  logic [31:0] rdata_q;

  // FIXED bursts (burst type 0) keep the same address; everything else
  // increments by the transfer size. WRAP is not used by the JTAG master.
  logic        wincr, rincr;
  assign wincr = (s_axi_awburst != 2'b00);
  assign rincr = (s_axi_arburst != 2'b00);

  logic        wincr_q, rincr_q;

  function automatic logic [31:0] next_addr(logic [31:0] a, logic [2:0] sz, logic incr);
    next_addr = incr ? (a + (32'd1 << sz)) : a;
  endfunction

  // ------------------------------------------------------------- write side --
  always_comb begin
    s_axi_awready = (wstate_q == W_IDLE);
    s_axi_wready  = (wstate_q == W_DATA) && sbus_rsp_i.gnt;
    s_axi_bvalid  = (wstate_q == W_RESP);
  end

  // ------------------------------------------------------------- read side --
  always_comb begin
    s_axi_arready = (rstate_q == R_IDLE);
    s_axi_rvalid  = (rstate_q == R_RESP);
    s_axi_rlast   = (rstate_q == R_RESP) && (rcnt_q == 8'h0);
  end

  assign s_axi_bresp  = 2'b00;  // OKAY
  assign s_axi_rresp  = 2'b00;  // OKAY
  assign s_axi_rdata  = rdata_q;

  // ------------------------------------------------------- sbus arbitration --
  // Writes take priority over reads; only one of the two FSMs drives the bus at
  // a time because a read cannot start while a write burst is streaming.
  always_comb begin
    sbus_req_o = '0;
    if (wstate_q == W_DATA && s_axi_wvalid) begin
      sbus_req_o.req   = 1'b1;
      sbus_req_o.we    = 1'b1;
      sbus_req_o.be    = s_axi_wstrb;
      sbus_req_o.addr  = waddr_q;
      sbus_req_o.wdata = s_axi_wdata;
    end else if (rstate_q == R_REQ) begin
      sbus_req_o.req   = 1'b1;
      sbus_req_o.we    = 1'b0;
      sbus_req_o.be    = 4'hF;
      sbus_req_o.addr  = raddr_q;
      sbus_req_o.wdata = 32'h0;
    end
  end

  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) begin
      wstate_q  <= W_IDLE;
      rstate_q  <= R_IDLE;
      waddr_q   <= 32'h0;
      raddr_q   <= 32'h0;
      rcnt_q    <= 8'h0;
      wsize_q   <= 3'd2;
      rsize_q   <= 3'd2;
      wincr_q   <= 1'b1;
      rincr_q   <= 1'b1;
      rdata_q   <= 32'h0;
      s_axi_bid <= '0;
      s_axi_rid <= '0;
    end else begin
      unique case (wstate_q)
        W_IDLE: if (s_axi_awvalid) begin
          waddr_q   <= s_axi_awaddr;
          wsize_q   <= s_axi_awsize;
          wincr_q   <= wincr;
          s_axi_bid <= s_axi_awid;
          wstate_q  <= W_DATA;
        end
        W_DATA: if (s_axi_wvalid && sbus_rsp_i.gnt) begin
          waddr_q <= next_addr(waddr_q, wsize_q, wincr_q);
          if (s_axi_wlast) wstate_q <= W_RESP;
        end
        W_RESP: if (s_axi_bready) wstate_q <= W_IDLE;
        default: wstate_q <= W_IDLE;
      endcase

      unique case (rstate_q)
        R_IDLE: if (s_axi_arvalid) begin
          raddr_q   <= s_axi_araddr;
          rsize_q   <= s_axi_arsize;
          rincr_q   <= rincr;
          rcnt_q    <= s_axi_arlen;
          s_axi_rid <= s_axi_arid;
          rstate_q  <= R_REQ;
        end
        // A write burst in progress owns the bus, so hold here until granted.
        R_REQ: if (sbus_rsp_i.gnt && !(wstate_q == W_DATA && s_axi_wvalid)) begin
          rstate_q <= R_WAIT;
        end
        R_WAIT: if (sbus_rsp_i.rvalid) begin
          rdata_q  <= sbus_rsp_i.rdata;
          rstate_q <= R_RESP;
        end
        R_RESP: if (s_axi_rready) begin
          if (rcnt_q == 8'h0) begin
            rstate_q <= R_IDLE;
          end else begin
            rcnt_q   <= rcnt_q - 8'h1;
            raddr_q  <= next_addr(raddr_q, rsize_q, rincr_q);
            rstate_q <= R_REQ;
          end
        end
        default: rstate_q <= R_IDLE;
      endcase
    end
  end

endmodule
