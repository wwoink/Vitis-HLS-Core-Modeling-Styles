# True RTL cycle counter (FPGA)

Measures the **actual hardware clock cycles** a benchmark takes on the softcore,
which the `mcycle` / `cycles_output` register cannot do — that register counts
modeled pipeline ticks (one per `INSTRUCTION_LOOP` iteration), while the HLS
schedule spends many real clocks per iteration. A CoreMark score from `rdcycle`
or `cycles_output` is therefore idealized (≈ assumes 1 cycle/stage); this counter
gives the real number.

## How it works

`debug_core.cpp` now drives a 1-bit output pin **`core_active`**, held high for
the whole run (low while idle / after completion). [`cycle_counter.v`](cycle_counter.v)
counts clock cycles while that pin is high and freezes the value when it drops,
so you can read it over JTAG.

```
core_active ___/‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾\___
            idle   running          done(frozen)
cycles       0   0,1,2,...,N         N  N  N  (held)
```

This requires re-synthesizing the **debug core** (it adds the `core_active`
port) — it has no effect in C-simulation, as expected.

## Vivado wiring

1. **Re-run C Synthesis on `debug_core.cpp`** and export the IP. The IP now has a
   new 1-bit output port `core_active`.
2. In the block design, **add `cycle_counter.v`** as a design source
   (*Add Sources → Add or create design sources*), then right-click the canvas →
   *Add Module* → `cycle_counter`.
3. Connect:
   | `cycle_counter` port | connect to |
   |----------------------|------------|
   | `clk` | the same clock that drives the HLS core (`ap_clk`, e.g. 100 MHz) |
   | `resetn` | the design's active-low reset (`ap_rst_n` / `…_aresetn`) |
   | `core_active` | the HLS core IP's new `core_active` output pin |
   | `cycles[63:0]` | an **AXI GPIO** input (see below) |
4. Add an **AXI GPIO** IP, *All Inputs*, **Enable Dual Channel**, both channels
   width 32:
   - `GPIO`  (channel 1) ← `cycles[31:0]`  (use a *Slice* IP, or split the bus)
   - `GPIO2` (channel 2) ← `cycles[63:32]`
   Connect its `S_AXI` to the same AXI interconnect the core's control port uses,
   and note the base address Vivado assigns (Address Editor).
5. Re-generate the bitstream.

> Single 32-bit channel is enough only for short runs: at 100 MHz a 32-bit
> counter wraps after ~43 s. A valid CoreMark run is ≥10 s, so use the full
> 64-bit (dual-channel) readout to be safe.

## Reading it over JTAG

AXI GPIO data registers: channel 1 at `BASE + 0x0`, channel 2 at `BASE + 0x8`.
After the run completes (tohost ≠ 0), read both and combine:

```tcl
set cyc_lo [mrd -value [expr {$GPIO_BASE + 0x0}]]   ;# cycles[31:0]
set cyc_hi [mrd -value [expr {$GPIO_BASE + 0x8}]]   ;# cycles[63:32]
set cycles [expr {($cyc_hi << 32) | ($cyc_lo & 0xFFFFFFFF)}]
```

`run_coremark.tcl` has a ready-to-use block for this — set `GPIO_BASE` there to
the address from step 4.

## Turning cycles into a score

```
CoreMark/MHz   = ITERATIONS * 1e6 / cycles          (clock-independent)
Iterations/Sec = ITERATIONS / (cycles / CLOCK_HZ)
effective CPI  = cycles / minstret                  (minstret from the debug core)
```

`ITERATIONS` is the value passed to `make`; `minstret` is the instruction count
the debug core reports in `instret_output` (AXI control reg) / `rdinstret`.
Comparing `cycles` (real) against `cycles_output` (idealized) shows your HLS
scheduling overhead directly.
