//==============================================================================
// cycle_counter.v
//
// Free-running TRUE RTL cycle counter for the HLS RISC-V softcore.
//
// The core's mcycle / cycles_output register counts modeled pipeline ticks
// (one per INSTRUCTION_LOOP iteration), NOT real clock cycles -- the HLS
// schedule spends many clocks per iteration. This module counts ACTUAL clock
// cycles while the core is executing, gated by 'core_active':
//
//   * rising edge of core_active  -> restart the count (new run)
//   * core_active high            -> count every clock
//   * core_active low after a run -> freeze (value held for JTAG readback)
//
// 'core_active' comes from hls_bram_glue{,_lanes}.v, which derives it by
// WATCHING THE MEMORY PORTS -- high from the first instruction fetch, low on the
// HTIF tohost write. It is NOT the core's own core_active pin. An HLS-driven pin
// cannot do this job: without volatile the writes are dead stores and the port
// constant-folds to zero, and with volatile HLS still only orders the volatile
// accesses, scheduling all of them into the final states so the pin rises after
// the program has finished. See the run-gate comment in hls_bram_glue_lanes.v.
// Watching the ports also brackets exactly the region the Ibex SoC measures,
// which is what makes the two cores' counts comparable.
//
// Wire 'cycles' to an AXI GPIO input and read it over JTAG after the run.
// CoreMark/MHz = iterations * 1e6 / cycles.
//==============================================================================
module cycle_counter #(
    parameter WIDTH = 64
)(
    input  wire             clk,          // ap_clk -- SAME clock as the HLS core
    input  wire             resetn,       // active-low reset (e.g. ap_rst_n)
    input  wire             core_active,  // run gate from hls_bram_glue{,_lanes}.v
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
