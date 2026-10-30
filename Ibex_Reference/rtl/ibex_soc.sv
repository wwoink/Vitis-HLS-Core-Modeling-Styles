// ibex_soc.sv -- Ibex + 256 KB on-chip RAM + control registers, with an AXI4
// slave port for the JTAG-to-AXI host. Board-independent; ibex_soc_top.sv adds
// the KCU116 clocking and pins, and the simulation testbench drives this module
// directly.
//
// The default parameters give an RV32I Ibex with no M extension, matching the
// HLS softcore's ISA (ENABLE_M_EXTENSION = false in onchip_core.cpp). Ibex
// always implements the C extension -- rv32zc_e has no "none" value -- but an
// -march=rv32i CoreMark image never issues a compressed instruction, so both
// cores execute the identical instruction stream.

module ibex_soc
  import ibex_soc_pkg::*;
#(
  parameter MemInitFile                         = "none",
  parameter int unsigned          AxiIdWidth      = 1,

  // Ibex configuration -- "small" (2-stage, no branch target ALU, no writeback
  // stage, no icache) with the multiplier removed for ISA parity.
  parameter ibex_pkg::rv32m_e     RV32M           = ibex_pkg::RV32MNone,
  parameter ibex_pkg::rv32b_e     RV32B           = ibex_pkg::RV32BNone,
  parameter ibex_pkg::rv32zc_e    RV32ZC          = ibex_pkg::RV32Zca,
  parameter ibex_pkg::regfile_e   RegFile         = ibex_pkg::RegFileFPGA,
  parameter bit                   BranchTargetALU = 1'b0,
  parameter bit                   WritebackStage  = 1'b0,
  parameter bit                   BranchPredictor = 1'b0,
  parameter bit                   ICache          = 1'b0
) (
  input  logic                 clk_i,
  input  logic                 rst_ni,

  // ---- AXI4 slave (JTAG-to-AXI master) ----
  input  logic [AxiIdWidth-1:0] s_axi_awid,
  input  logic [31:0]           s_axi_awaddr,
  input  logic [7:0]            s_axi_awlen,
  input  logic [2:0]            s_axi_awsize,
  input  logic [1:0]            s_axi_awburst,
  input  logic                  s_axi_awvalid,
  output logic                  s_axi_awready,
  input  logic [31:0]           s_axi_wdata,
  input  logic [3:0]            s_axi_wstrb,
  input  logic                  s_axi_wlast,
  input  logic                  s_axi_wvalid,
  output logic                  s_axi_wready,
  output logic [AxiIdWidth-1:0] s_axi_bid,
  output logic [1:0]            s_axi_bresp,
  output logic                  s_axi_bvalid,
  input  logic                  s_axi_bready,
  input  logic [AxiIdWidth-1:0] s_axi_arid,
  input  logic [31:0]           s_axi_araddr,
  input  logic [7:0]            s_axi_arlen,
  input  logic [2:0]            s_axi_arsize,
  input  logic [1:0]            s_axi_arburst,
  input  logic                  s_axi_arvalid,
  output logic                  s_axi_arready,
  output logic [AxiIdWidth-1:0] s_axi_rid,
  output logic [31:0]           s_axi_rdata,
  output logic [1:0]            s_axi_rresp,
  output logic                  s_axi_rlast,
  output logic                  s_axi_rvalid,
  input  logic                  s_axi_rready,

  // ---- Status ----
  output logic                  core_active_o,
  output logic                  core_run_o,
  output logic                  done_o,
  output logic                  core_sleep_o,
  output logic [3:0]            user_leds_o
);

  // ------------------------------------------------------------------------
  // Ibex instance
  // ------------------------------------------------------------------------
  logic        instr_req, instr_gnt, instr_rvalid;
  logic [31:0] instr_addr, instr_rdata;

  logic        data_req, data_gnt, data_rvalid, data_we;
  logic [3:0]  data_be;
  logic [31:0] data_addr, data_wdata, data_rdata;

  logic        core_run, ctr_clear, done_q;
  logic [31:0] tohost_q;
  logic [63:0] cycles;
  logic [3:0]  user_leds;

  // Ibex is held in reset until the host sets CTRL.run, so every measured run
  // starts from an identical machine state.
  logic core_rst_n;
  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) core_rst_n <= 1'b0;
    else         core_rst_n <= core_run;
  end

  ibex_top #(
    .BaseIsa          (ibex_pkg::BaseIsaRV32I),
    .PMPEnable        (1'b0),
    .MHPMCounterNum   (0),
    .MHPMCounterWidth (40),
    .RV32E            (1'b0),
    .RV32M            (RV32M),
    .RV32B            (RV32B),
    .RV32ZC           (RV32ZC),
    .RegFile          (RegFile),
    .BranchTargetALU  (BranchTargetALU),
    .WritebackStage   (WritebackStage),
    .ICache           (ICache),
    .ICacheECC        (1'b0),
    .ICacheScramble   (1'b0),
    .BranchPredictor  (BranchPredictor),
    .DbgTriggerEn     (1'b0),
    .SecureIbex       (1'b0)
  ) u_ibex (
    .clk_i                   (clk_i),
    .rst_ni                  (core_rst_n),

    .test_en_i               (1'b0),
    .scan_rst_ni             (1'b1),
    .ram_cfg_icache_tag_i    ('{default: prim_ram_1p_pkg::RAM_1P_CFG_REQ_DEFAULT}),
    .ram_cfg_icache_tag_o    (),
    .ram_cfg_icache_data_i   ('{default: prim_ram_1p_pkg::RAM_1P_CFG_REQ_DEFAULT}),
    .ram_cfg_icache_data_o   (),

    .hart_id_i               (32'h0),
    .boot_addr_i             (BootAddr),          // reset PC = BootAddr + 0x80
    .trvk_heap_base_addr_i   (32'h0),

    .instr_req_o             (instr_req),
    .instr_gnt_i             (instr_gnt),
    .instr_rvalid_i          (instr_rvalid),
    .instr_addr_o            (instr_addr),
    .instr_rdata_i           (instr_rdata),
    .instr_rdata_intg_i      (7'h0),
    .instr_err_i             (1'b0),

    .data_req_o              (data_req),
    .data_gnt_i              (data_gnt),
    .data_rvalid_i           (data_rvalid),
    .data_we_o               (data_we),
    .data_be_o               (data_be),
    .data_addr_o             (data_addr),
    .data_wdata_o            (data_wdata),
    .data_wdata_intg_o       (),
    .data_tag_o              (),
    .data_rdata_i            (data_rdata),
    .data_rdata_intg_i       (7'h0),
    .data_tag_i              (1'b0),
    .data_err_i              (1'b0),

    .trvk_revbm_req_o        (),
    .trvk_revbm_gnt_i        (1'b0),
    .trvk_revbm_rvalid_i     (1'b0),
    .trvk_revbm_addr_o       (),
    .trvk_revbm_rdata_i      (32'h0),
    .trvk_revbm_rdata_intg_i (7'h0),
    .trvk_revbm_err_i        (1'b0),

    .irq_software_i          (1'b0),
    .irq_timer_i             (1'b0),
    .irq_external_i          (1'b0),
    .irq_fast_i              (15'h0),
    .irq_nm_i                (1'b0),

    .scramble_key_valid_i    (1'b0),
    .scramble_key_i          ('0),
    .scramble_nonce_i        ('0),
    .scramble_req_o          (),

    .debug_req_i             (1'b0),
    .crash_dump_o            (),
    .double_fault_seen_o     (),

    .fetch_enable_i          (core_run ? ibex_pkg::IbexMuBiOn : ibex_pkg::IbexMuBiOff),
    .mcounteren_writable_i   (ibex_pkg::IbexMuBiOn),
    .alert_minor_o           (),
    .alert_major_internal_o  (),
    .alert_major_bus_o       (),
    .core_sleep_o            (core_sleep_o),

    .lockstep_cmp_en_o       (),

    .data_req_shadow_o       (),
    .data_we_shadow_o        (),
    .data_be_shadow_o        (),
    .data_addr_shadow_o      (),
    .data_wdata_shadow_o     (),
    .data_wdata_intg_shadow_o(),
    .instr_req_shadow_o      (),
    .instr_addr_shadow_o     ()
  );

  // ------------------------------------------------------------------------
  // Address decode
  // ------------------------------------------------------------------------
  // Only the control window is carved out; everything else lands in RAM (the
  // index is truncated to RamAddrWidth), so a stray access can never hang the
  // bus waiting for a response that will not come.
  sbus_req_t core_req, host_req;
  sbus_rsp_t core_ctrl_rsp, host_ctrl_rsp;

  assign core_req.req   = data_req;
  assign core_req.we    = data_we;
  assign core_req.be    = data_be;
  assign core_req.addr  = data_addr;
  assign core_req.wdata = data_wdata;

  logic core_to_ctrl, host_to_ctrl;
  assign core_to_ctrl = (core_req.addr[31:28] == CtrlBase[31:28]);
  assign host_to_ctrl = (host_req.addr[31:28] == CtrlBase[31:28]);

  // ------------------------------------------------------------------------
  // RAM port B arbitration (Ibex data vs. host)
  // ------------------------------------------------------------------------
  sbus_req_t ram_a_req, ram_b_req;
  sbus_rsp_t ram_a_rsp, ram_b_rsp;

  logic core_ram_want, host_ram_want, core_ram_sel, host_ram_sel;
  logic [3:0] host_wait_q;

  // HTIF syscall acknowledge, described at FromHostAddr in ibex_soc_pkg.
  logic       htif_ack_pending_q, htif_ack_sel;
  sbus_req_t  htif_ack_req;

  assign core_ram_want = core_req.req && !core_to_ctrl;
  assign host_ram_want = host_req.req && !host_to_ctrl;

  assign htif_ack_req = '{req:   1'b1,
                          we:    1'b1,
                          be:    4'hF,
                          addr:  FromHostAddr,
                          wdata: 32'h1};

  // The acknowledge takes priority for the single cycle it needs. The core is
  // spinning on `while (fromhost == 0)` at this point, so it cannot make
  // progress until the write lands -- deferring it behind the core would
  // deadlock.
  assign htif_ack_sel = htif_ack_pending_q;

  // Otherwise Ibex has priority so that JTAG traffic cannot slow a measured
  // run; the starvation counter guarantees the host still makes progress if
  // software happens to hammer memory while the host is reading.
  assign host_ram_sel = !htif_ack_sel && host_ram_want &&
                        (!core_ram_want || (host_wait_q == 4'hF));
  assign core_ram_sel = !htif_ack_sel && core_ram_want && !host_ram_sel;

  always_comb begin
    ram_b_req = '0;
    if (htif_ack_sel)      ram_b_req = htif_ack_req;
    else if (host_ram_sel) ram_b_req = host_req;
    else if (core_ram_sel) ram_b_req = core_req;
  end

  // Two bits because a RAM response now belongs to one of three requesters and
  // must not be handed to the wrong one.
  typedef enum logic [1:0] { OwnCore, OwnHost, OwnHtif } ram_owner_e;
  ram_owner_e ram_owner_q;

  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) begin
      host_wait_q <= 4'h0;
      ram_owner_q <= OwnCore;
    end else begin
      if (host_ram_sel)       host_wait_q <= 4'h0;
      else if (host_ram_want) host_wait_q <= host_wait_q + 4'h1;

      if (htif_ack_sel)      ram_owner_q <= OwnHtif;
      else if (host_ram_sel) ram_owner_q <= OwnHost;
      else                   ram_owner_q <= OwnCore;
    end
  end

  // Instruction fetch owns port A outright.
  assign ram_a_req.req   = instr_req;
  assign ram_a_req.we    = 1'b0;
  assign ram_a_req.be    = 4'hF;
  assign ram_a_req.addr  = instr_addr;
  assign ram_a_req.wdata = 32'h0;

  assign instr_gnt    = ram_a_rsp.gnt;
  assign instr_rvalid = ram_a_rsp.rvalid;
  assign instr_rdata  = ram_a_rsp.rdata;

  ibex_ram #(
    .MemInitFile (MemInitFile)
  ) u_ram (
    .clk_i   (clk_i),
    .rst_ni  (rst_ni),
    .a_req_i (ram_a_req),
    .a_rsp_o (ram_a_rsp),
    .b_req_i (ram_b_req),
    .b_rsp_o (ram_b_rsp)
  );

  // ------------------------------------------------------------------------
  // Response routing
  // ------------------------------------------------------------------------
  logic core_ram_rvalid, host_ram_rvalid;
  assign core_ram_rvalid = ram_b_rsp.rvalid && (ram_owner_q == OwnCore);
  assign host_ram_rvalid = ram_b_rsp.rvalid && (ram_owner_q == OwnHost);

  // Ibex issues at most one outstanding data request and the AXI bridge at most
  // one transaction, so a RAM response and a control response can never collide
  // on the same master.
  assign data_gnt    = core_to_ctrl ? core_ctrl_rsp.gnt : core_ram_sel;
  assign data_rvalid = core_ctrl_rsp.rvalid || core_ram_rvalid;
  assign data_rdata  = core_ctrl_rsp.rvalid ? core_ctrl_rsp.rdata : ram_b_rsp.rdata;

  sbus_rsp_t host_rsp;
  assign host_rsp.gnt    = host_to_ctrl ? host_ctrl_rsp.gnt : host_ram_sel;
  assign host_rsp.rvalid = host_ctrl_rsp.rvalid || host_ram_rvalid;
  assign host_rsp.rdata  = host_ctrl_rsp.rvalid ? host_ctrl_rsp.rdata : ram_b_rsp.rdata;

  // ------------------------------------------------------------------------
  // HTIF run-completion detection
  // ------------------------------------------------------------------------
  // The CoreMark port ends by writing an odd value to tohost (0x8000_1000).
  // Catching that write in hardware stops the cycle counter at exactly the same
  // point the HLS core stops, and lets the host poll a status register instead
  // of polling memory -- so polling never touches the core's memory port.
  logic tohost_write, tohost_hit, htif_syscall;
  assign tohost_write = core_ram_sel && core_req.we && core_req.be[0] &&
                        (core_req.addr[31:2] == ToHostAddr[31:2]);

  // Odd -> the program is finished. Even and non-zero -> a syscall request
  // pointing at a magic_mem block, which only needs acknowledging.
  assign tohost_hit    = tohost_write &&  core_req.wdata[0];
  assign htif_syscall  = tohost_write && !core_req.wdata[0] && (core_req.wdata != 32'h0);

  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) begin
      done_q             <= 1'b0;
      tohost_q           <= 32'h0;
      htif_ack_pending_q <= 1'b0;
    end else if (!core_run) begin
      done_q             <= 1'b0;
      tohost_q           <= 32'h0;
      htif_ack_pending_q <= 1'b0;
    end else begin
      if (tohost_hit && !done_q) begin
        done_q   <= 1'b1;
        tohost_q <= core_req.wdata;
      end
      if (htif_syscall)         htif_ack_pending_q <= 1'b1;
      else if (htif_ack_sel)    htif_ack_pending_q <= 1'b0;
    end
  end

  assign core_active_o = core_run && !done_q;
  assign core_run_o    = core_run;
  assign done_o        = done_q;
  assign user_leds_o   = user_leds;

  // ------------------------------------------------------------------------
  // Cycle counter (identical module to the one used on the HLS core)
  // ------------------------------------------------------------------------
  cycle_counter #(
    .WIDTH (64)
  ) u_cycles (
    .clk         (clk_i),
    .resetn      (rst_ni && !ctr_clear),
    .core_active (core_active_o),
    .cycles      (cycles)
  );

  // ------------------------------------------------------------------------
  // Control registers
  // ------------------------------------------------------------------------
  sbus_req_t ctrl_host_req, ctrl_core_req;
  always_comb begin
    ctrl_host_req = host_req;
    ctrl_core_req = core_req;
    ctrl_host_req.req = host_req.req && host_to_ctrl;
    ctrl_core_req.req = core_req.req && core_to_ctrl;
  end

  ibex_soc_ctrl u_ctrl (
    .clk_i         (clk_i),
    .rst_ni        (rst_ni),
    .host_req_i    (ctrl_host_req),
    .host_rsp_o    (host_ctrl_rsp),
    .core_req_i    (ctrl_core_req),
    .core_rsp_o    (core_ctrl_rsp),
    .core_run_o    (core_run),
    .ctr_clear_o   (ctr_clear),
    .leds_o        (user_leds),
    .core_active_i (core_active_o),
    .done_i        (done_q),
    .core_sleep_i  (core_sleep_o),
    .tohost_i      (tohost_q),
    .cycles_i      (cycles)
  );

  // ------------------------------------------------------------------------
  // AXI4 bridge
  // ------------------------------------------------------------------------
  ibex_axi_slave #(
    .IdWidth (AxiIdWidth)
  ) u_axi (
    .clk_i         (clk_i),
    .rst_ni        (rst_ni),
    .s_axi_awid    (s_axi_awid),
    .s_axi_awaddr  (s_axi_awaddr),
    .s_axi_awlen   (s_axi_awlen),
    .s_axi_awsize  (s_axi_awsize),
    .s_axi_awburst (s_axi_awburst),
    .s_axi_awvalid (s_axi_awvalid),
    .s_axi_awready (s_axi_awready),
    .s_axi_wdata   (s_axi_wdata),
    .s_axi_wstrb   (s_axi_wstrb),
    .s_axi_wlast   (s_axi_wlast),
    .s_axi_wvalid  (s_axi_wvalid),
    .s_axi_wready  (s_axi_wready),
    .s_axi_bid     (s_axi_bid),
    .s_axi_bresp   (s_axi_bresp),
    .s_axi_bvalid  (s_axi_bvalid),
    .s_axi_bready  (s_axi_bready),
    .s_axi_arid    (s_axi_arid),
    .s_axi_araddr  (s_axi_araddr),
    .s_axi_arlen   (s_axi_arlen),
    .s_axi_arsize  (s_axi_arsize),
    .s_axi_arburst (s_axi_arburst),
    .s_axi_arvalid (s_axi_arvalid),
    .s_axi_arready (s_axi_arready),
    .s_axi_rid     (s_axi_rid),
    .s_axi_rdata   (s_axi_rdata),
    .s_axi_rresp   (s_axi_rresp),
    .s_axi_rlast   (s_axi_rlast),
    .s_axi_rvalid  (s_axi_rvalid),
    .s_axi_rready  (s_axi_rready),
    .sbus_req_o    (host_req),
    .sbus_rsp_i    (host_rsp)
  );

endmodule
