// ibex_soc_top.sv -- KCU116 (xcku5p-ffvb676-2-e) board top level.
//
// Takes the 300 MHz differential system clock, divides it down to the core
// clock with an MMCM, and instantiates the SoC plus a JTAG-to-AXI master. The
// only board resources used are the clock, the CPU_RESET button and the LEDs,
// so nothing here depends on board files being installed.
//
// The host talks to the design exactly the way run_coremark.tcl already talks
// to the HLS core: XSCT -> JTAG-to-AXI master -> AXI4 -> memory / control regs.

module ibex_soc_top #(
  // The MMCM multiplies the 300 MHz input up to a VCO inside the part's
  // 800-1600 MHz range, then divides back down to the core clock. Both the
  // multiplier and the divider are solved for by scripts/mmcm_solve.tcl, which
  // is what makes an Fmax sweep possible -- see the note there.
  // Informational: the core clock the MMCM settings below were solved for. It
  // no longer drives the divider (see ClkOut0DivX8) but the build script prints
  // it and the sweep records it.
  parameter int CoreMhz     = 100,
  // MMCM feedback multiplier and CLKOUT0 divider, both times 8. The MMCM steps
  // each in 0.125 increments, so x8 makes them exact integers that pass through
  // synth_design -generic without real-number quoting problems. Defaults
  // reproduce the original fixed 1200 MHz VCO at 100 MHz: M = 32/8 = 4.0,
  // D = 96/8 = 12.0. scripts/mmcm_solve.tcl computes them for any target.
  parameter int ClkFbMultX8  = 32,
  parameter int ClkOut0DivX8 = 96,
  parameter     MemInitFile = "none"
) (
  input  logic       sysclk_300_p,
  input  logic       sysclk_300_n,
  input  logic       cpu_reset,      // KCU116 CPU_RESET push button, active high
  output logic [7:0] led
);

  // ------------------------------------------------------------------ clocking
  localparam real ClkFbMult  = real'(ClkFbMultX8)  / 8.0;
  localparam real ClkOut0Div = real'(ClkOut0DivX8) / 8.0;

  logic sysclk_ibuf, clk_core, clk_unbuf, clkfb, clkfb_unbuf, mmcm_locked;

  IBUFDS u_sysclk_ibuf (
    .I  (sysclk_300_p),
    .IB (sysclk_300_n),
    .O  (sysclk_ibuf)
  );

  MMCME4_BASE #(
    .BANDWIDTH          ("OPTIMIZED"),
    .CLKFBOUT_MULT_F    (ClkFbMult),
    .CLKFBOUT_PHASE     (0.0),
    .CLKIN1_PERIOD      (3.333),
    .CLKOUT0_DIVIDE_F   (ClkOut0Div),
    .CLKOUT0_DUTY_CYCLE (0.5),
    .CLKOUT0_PHASE      (0.0),
    .DIVCLK_DIVIDE      (1),
    .REF_JITTER1        (0.0),
    .STARTUP_WAIT       ("FALSE")
  ) u_mmcm (
    .CLKOUT0  (clk_unbuf),
    .CLKOUT0B (),
    .CLKOUT1  (),
    .CLKOUT1B (),
    .CLKOUT2  (),
    .CLKOUT2B (),
    .CLKOUT3  (),
    .CLKOUT3B (),
    .CLKOUT4  (),
    .CLKOUT5  (),
    .CLKOUT6  (),
    .CLKFBOUT (clkfb_unbuf),
    .CLKFBOUTB(),
    .LOCKED   (mmcm_locked),
    .CLKIN1   (sysclk_ibuf),
    .PWRDWN   (1'b0),
    .RST      (1'b0),
    .CLKFBIN  (clkfb)
  );

  BUFG u_bufg_fb   (.I (clkfb_unbuf), .O (clkfb));
  BUFG u_bufg_core (.I (clk_unbuf),   .O (clk_core));

  // --------------------------------------------------------------------- reset
  // Asynchronously asserted, synchronously released.
  logic [2:0] rst_sync_q;
  logic       rst_n;
  logic       rst_src_n;

  assign rst_src_n = mmcm_locked && !cpu_reset;

  always_ff @(posedge clk_core or negedge rst_src_n) begin
    if (!rst_src_n) rst_sync_q <= 3'b000;
    else            rst_sync_q <= {rst_sync_q[1:0], 1'b1};
  end
  assign rst_n = rst_sync_q[2];

  // ------------------------------------------------------------- JTAG-to-AXI
  localparam int unsigned AxiIdWidth = 1;

  logic [AxiIdWidth-1:0] axi_awid,  axi_bid,  axi_arid,  axi_rid;
  logic [31:0]           axi_awaddr, axi_araddr, axi_wdata, axi_rdata;
  logic [7:0]            axi_awlen,  axi_arlen;
  logic [2:0]            axi_awsize, axi_arsize;
  logic [1:0]            axi_awburst, axi_arburst, axi_bresp, axi_rresp;
  logic [3:0]            axi_wstrb;
  logic                  axi_awvalid, axi_awready, axi_wvalid, axi_wready, axi_wlast;
  logic                  axi_bvalid,  axi_bready;
  logic                  axi_arvalid, axi_arready, axi_rvalid, axi_rready, axi_rlast;

  jtag_axi_0 u_jtag_axi (
    .aclk          (clk_core),
    .aresetn       (rst_n),
    .m_axi_awid    (axi_awid),
    .m_axi_awaddr  (axi_awaddr),
    .m_axi_awlen   (axi_awlen),
    .m_axi_awsize  (axi_awsize),
    .m_axi_awburst (axi_awburst),
    .m_axi_awlock  (),
    .m_axi_awcache (),
    .m_axi_awprot  (),
    .m_axi_awqos   (),
    .m_axi_awvalid (axi_awvalid),
    .m_axi_awready (axi_awready),
    .m_axi_wdata   (axi_wdata),
    .m_axi_wstrb   (axi_wstrb),
    .m_axi_wlast   (axi_wlast),
    .m_axi_wvalid  (axi_wvalid),
    .m_axi_wready  (axi_wready),
    .m_axi_bid     (axi_bid),
    .m_axi_bresp   (axi_bresp),
    .m_axi_bvalid  (axi_bvalid),
    .m_axi_bready  (axi_bready),
    .m_axi_arid    (axi_arid),
    .m_axi_araddr  (axi_araddr),
    .m_axi_arlen   (axi_arlen),
    .m_axi_arsize  (axi_arsize),
    .m_axi_arburst (axi_arburst),
    .m_axi_arlock  (),
    .m_axi_arcache (),
    .m_axi_arprot  (),
    .m_axi_arqos   (),
    .m_axi_arvalid (axi_arvalid),
    .m_axi_arready (axi_arready),
    .m_axi_rid     (axi_rid),
    .m_axi_rdata   (axi_rdata),
    .m_axi_rresp   (axi_rresp),
    .m_axi_rlast   (axi_rlast),
    .m_axi_rvalid  (axi_rvalid),
    .m_axi_rready  (axi_rready)
  );

  // ----------------------------------------------------------------- the SoC
  logic core_active, core_run, done, core_sleep;
  logic [3:0] user_leds;

  ibex_soc #(
    .MemInitFile (MemInitFile),
    .AxiIdWidth  (AxiIdWidth)
  ) u_soc (
    .clk_i         (clk_core),
    .rst_ni        (rst_n),

    .s_axi_awid    (axi_awid),
    .s_axi_awaddr  (axi_awaddr),
    .s_axi_awlen   (axi_awlen),
    .s_axi_awsize  (axi_awsize),
    .s_axi_awburst (axi_awburst),
    .s_axi_awvalid (axi_awvalid),
    .s_axi_awready (axi_awready),
    .s_axi_wdata   (axi_wdata),
    .s_axi_wstrb   (axi_wstrb),
    .s_axi_wlast   (axi_wlast),
    .s_axi_wvalid  (axi_wvalid),
    .s_axi_wready  (axi_wready),
    .s_axi_bid     (axi_bid),
    .s_axi_bresp   (axi_bresp),
    .s_axi_bvalid  (axi_bvalid),
    .s_axi_bready  (axi_bready),
    .s_axi_arid    (axi_arid),
    .s_axi_araddr  (axi_araddr),
    .s_axi_arlen   (axi_arlen),
    .s_axi_arsize  (axi_arsize),
    .s_axi_arburst (axi_arburst),
    .s_axi_arvalid (axi_arvalid),
    .s_axi_arready (axi_arready),
    .s_axi_rid     (axi_rid),
    .s_axi_rdata   (axi_rdata),
    .s_axi_rresp   (axi_rresp),
    .s_axi_rlast   (axi_rlast),
    .s_axi_rvalid  (axi_rvalid),
    .s_axi_rready  (axi_rready),

    .core_active_o (core_active),
    .core_run_o    (core_run),
    .done_o        (done),
    .core_sleep_o  (core_sleep),
    .user_leds_o   (user_leds)
  );

  // -------------------------------------------------------------------- LEDs
  // led[0] blinks whenever the core clock is alive, which is the first thing
  // worth knowing when the board comes up.
  logic [25:0] heartbeat_q;
  always_ff @(posedge clk_core or negedge rst_n) begin
    if (!rst_n) heartbeat_q <= '0;
    else        heartbeat_q <= heartbeat_q + 1'b1;
  end

  assign led = {user_leds, core_sleep, done, core_active, heartbeat_q[25]};

endmodule
