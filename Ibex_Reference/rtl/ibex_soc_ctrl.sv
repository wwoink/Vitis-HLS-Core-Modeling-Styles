// ibex_soc_ctrl.sv -- control / status registers for the KCU116 Ibex SoC.
//
// Two independent sbus ports: one for the JTAG-to-AXI master (the host) and one
// for Ibex's own data port (so software can drive LEDs or latch cycle-count
// markers around a region of interest). Keeping the host port separate from the
// core port means polling the run status over JTAG never arbitrates against the
// core and therefore never perturbs the measurement.
//
// Every read has a fixed one-cycle latency, matching the on-chip RAM, so the
// SoC's response mux needs no per-slave latency tracking.

module ibex_soc_ctrl
  import ibex_soc_pkg::*;
(
  input  logic        clk_i,
  input  logic        rst_ni,

  // Host (JTAG-to-AXI) port
  input  sbus_req_t   host_req_i,
  output sbus_rsp_t   host_rsp_o,

  // Ibex data port
  input  sbus_req_t   core_req_i,
  output sbus_rsp_t   core_rsp_o,

  // Control outputs
  output logic        core_run_o,     // level: 1 releases Ibex from reset
  output logic        ctr_clear_o,    // single-cycle pulse
  output logic [3:0]  leds_o,

  // Status inputs
  input  logic        core_active_i,
  input  logic        done_i,
  input  logic        core_sleep_i,
  input  logic [31:0] tohost_i,
  input  logic [63:0] cycles_i
);

  logic        core_run_q;
  logic [3:0]  leds_q;
  logic [63:0] mark_a_q, mark_b_q;

  // Both ports are always ready; reads return one cycle later.
  assign host_rsp_o.gnt = host_req_i.req;
  assign core_rsp_o.gnt = core_req_i.req;

  // ---------------------------------------------------------------- reads --
  function automatic logic [31:0] reg_read(logic [31:0] addr);
    unique case (addr[7:0])
      RegId[7:0]      : reg_read = SocId;
      RegCtrl[7:0]    : reg_read = {31'b0, core_run_q};
      RegStatus[7:0]  : reg_read = {29'b0, core_sleep_i, done_i, core_active_i};
      RegToHost[7:0]  : reg_read = tohost_i;
      RegCyclesLo[7:0]: reg_read = cycles_i[31:0];
      RegCyclesHi[7:0]: reg_read = cycles_i[63:32];
      RegLeds[7:0]    : reg_read = {28'b0, leds_q};
      RegMarkALo[7:0] : reg_read = mark_a_q[31:0];
      RegMarkAHi[7:0] : reg_read = mark_a_q[63:32];
      RegMarkBLo[7:0] : reg_read = mark_b_q[31:0];
      RegMarkBHi[7:0] : reg_read = mark_b_q[63:32];
      default         : reg_read = 32'h0;
    endcase
  endfunction

  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) begin
      host_rsp_o.rvalid <= 1'b0;
      host_rsp_o.rdata  <= 32'h0;
      core_rsp_o.rvalid <= 1'b0;
      core_rsp_o.rdata  <= 32'h0;
    end else begin
      host_rsp_o.rvalid <= host_req_i.req;
      host_rsp_o.rdata  <= reg_read(host_req_i.addr);
      core_rsp_o.rvalid <= core_req_i.req;
      core_rsp_o.rdata  <= reg_read(core_req_i.addr);
    end
  end

  // --------------------------------------------------------------- writes --
  // The host wins a same-cycle conflict; in practice the host only writes while
  // the core is halted, so this never arbitrates in a real run.
  logic        wr_en;
  logic [31:0] wr_addr, wr_data;

  always_comb begin
    if (host_req_i.req && host_req_i.we) begin
      wr_en   = 1'b1;
      wr_addr = host_req_i.addr;
      wr_data = host_req_i.wdata;
    end else begin
      wr_en   = core_req_i.req && core_req_i.we;
      wr_addr = core_req_i.addr;
      wr_data = core_req_i.wdata;
    end
  end

  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) begin
      core_run_q  <= 1'b0;
      ctr_clear_o <= 1'b0;
      leds_q      <= 4'h0;
      mark_a_q    <= 64'h0;
      mark_b_q    <= 64'h0;
    end else begin
      ctr_clear_o <= 1'b0;
      if (wr_en) begin
        unique case (wr_addr[7:0])
          RegCtrl[7:0] : begin
            core_run_q  <= wr_data[0];
            ctr_clear_o <= wr_data[1];
          end
          RegLeds[7:0] : leds_q   <= wr_data[3:0];
          RegMarkA[7:0]: mark_a_q <= cycles_i;
          RegMarkB[7:0]: mark_b_q <= cycles_i;
          default      : ;  // read-only or unmapped
        endcase
      end
    end
  end

  assign core_run_o = core_run_q;
  assign leds_o     = leds_q;

endmodule
