//==============================================================================
// cycle_counter.v
//
// Free-running TRUE RTL cycle counter -- Ibex SoC copy.
//
// This is the SAME module the HLS flow uses (hw/rtl/cycle_counter.v); the two
// are logically identical, which is what makes the two cores' cycle counts
// comparable. Each build flow carries its own copy because they are separate
// Vivado projects with separate source lists.
//
// It counts ACTUAL clock cycles while the core is executing, gated by
// 'core_active':
//
//   * rising edge of core_active  -> restart the count (new run)
//   * core_active high            -> count every clock
//   * core_active low after a run -> freeze (value held for JTAG readback)
//
// Here the gate is ibex_soc's core_active_o (= core_run && !done_q): it comes up
// once the core is released and drops when the HTIF tohost write is seen on the
// core's data port -- an odd value to 0x80001000. That is the same region the
// HLS side brackets, where the gate is derived in hls_bram_glue{,_lanes}.v by
// watching the memory ports instead.
//
// Wire 'cycles' to an AXI GPIO input and read it over JTAG after the run.
// CoreMark/MHz = iterations * 1e6 / cycles.
//==============================================================================
module cycle_counter #(
    parameter WIDTH = 64
)(
    input  wire             clk,          // ap_clk -- SAME clock as the HLS core
    input  wire             resetn,       // active-low reset (e.g. ap_rst_n)
    input  wire             core_active,  // 'core_active' pin from the HLS core
    output reg  [WIDTH-1:0] cycles        // -> AXI GPIO input (JTAG readback)
);

    reg core_active_d;

    always @(posedge clk) begin
        if (!resetn) begin
            cycles        <= {WIDTH{1'b0}};
            core_active_d <= 1'b0;
        end else begin
            core_active_d <= core_active;

            if (core_active & ~core_active_d) begin
                // New run starting: clear so each measurement is independent.
                cycles <= {WIDTH{1'b0}};
            end else if (core_active) begin
                // Count real clocks for the duration of the run.
                cycles <= cycles + 1'b1;
            end
            // else: run finished -> hold the final value until the next run.
        end
    end

endmodule
