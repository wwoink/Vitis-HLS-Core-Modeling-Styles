# The KCU116 flow

Builds either HLS core into a bitstream for the AMD KCU116
(`xcku5p-ffvb676-2-e`). Both cores present the identical `riscv_step` top-level
interface, so one script covers them.

```
  JTAG-to-AXI ── SmartConnect ─┬─ riscv_step  s_axi_control  @ 0x40000000
                               ├─ axi_gpio    (cycles[63:0]) @ 0x40010000
                               ├─ axi_bram_ctrl_imem         @ 0x80000000  256 KB
                               └─ axi_bram_ctrl_dmem         @ 0xC0000000  256 KB

  blk_mem_gen_imem  port A ← AXI BRAM controller (program load)
                    port B ← hls_bram_glue ← riscv_step imem_*  (read only)
  blk_mem_gen_dmem  port A ← AXI BRAM controller (load + result readback)
                    port B ← hls_bram_glue ← riscv_step dmem_*  (read/write)

  cycle_counter ← hls_bram_glue core_active → axi_gpio   (true RTL cycles)
```

`imem` and `dmem` are separate memories because the core presents two
independent single-port `ap_memory` interfaces. That mirrors the C testbench,
which keeps two arrays and copies the image into both — so **the loader must
write the program to both base addresses**.

## Contents

| File | Role |
|---|---|
| `scripts/build_hls_bitstream.tcl` | Vivado project + block design + bitstream. Reads the exported HLS IP. |
| `scripts/create_bd.tcl` | Builds the block design above. |
| `rtl/hls_bram_glue.v` | `ap_memory` to BRAM glue for a **single 32-bit** data port (algorithmic core, `II = 2` revision). |
| `rtl/hls_bram_glue_lanes.v` | Glue for **four byte-wide** data ports — the cycle-optimized core. |
| `rtl/hls_bram_glue_strb.v` | Glue for **one 36-bit** port whose top four bits carry the byte-write strobe — the area-optimized core. |
| `rtl/cycle_counter.v` | Counts real clocks while the run gate is high. |
| `constraints/kcu116_hls.xdc` | Pin constraints (300 MHz differential system clock, reset). |

## Building

```
vivado -mode batch -source hw/scripts/build_hls_bitstream.tcl
vivado -mode batch -source hw/scripts/build_hls_bitstream.tcl -tclargs bd_only
vivado -mode batch -source hw/scripts/build_hls_bitstream.tcl -tclargs force mhz 150
```

Re-run C Synthesis and re-export the IP from Vitis HLS first — the script reads
the exported IP, not the C++ source.

Five targets build from sources in this repository:

| `-tclargs` | Source | Glue (`lanes`) | Core ID |
|---|---|---|---|
| *(default)* or `pipelined` | `Pipelined_Cycle_Optimized/src/pipelined_core.cpp` | `hls_bram_glue_lanes` (1) | `0xC0DE0003` |
| `pipelined_rfram9` | `Pipelined_Area_Optimized/src/core.cpp` @ 9 ns | `hls_bram_glue_strb` (2) | `0xC0DE000B` |
| `pipelined_rfram8` | the same source @ 8 ns | `hls_bram_glue_strb` (2) | `0xC0DE000A` |
| `pipelined_ii2` | `Pipelined_Cycle_Optimized/src/pipelined_core_ii2_wordport.cpp` | `hls_bram_glue` (0) | `0xC0DE0001` |
| `algorithmic` | `Algorithmic_Style_Core/src/algorithmic_core.cpp` | `hls_bram_glue` (0) | `0xC0DE0002` |

`ii1` is kept as an alias for `pipelined` so older scripts keep working, and the
project directory keeps its historical `ii1_kcu116` name so that already-measured
builds stay valid.

The two `rfram` targets differ **only** in the HLS clock target passed to C
synthesis, which is set in the component's `hls_config.cfg`, not here. Same C
source, same switch set, cycle-identical results; the tighter target buys more
pipeline registers and a shorter path between them. The script reads whichever
IP you exported, so export from the component built at the target you want.

The script also carries targets for earlier points on the area sweep
(`pipelined_cuts*`, `pipelined_compact`, `pipelined_strb`, `pipelined_rfram`).
**Those sources are not published here**, so those targets will fail on a missing
source.

`bd_only` stops after creating and validating the block design, which is what
you want while iterating on wiring. It is a real Vivado project, not a
non-project flow, so it opens in the GUI for inspection.

## Why the cycle counter is gated from the glue and not from the core

The core's `mcycle` register — and the IP's `cycles_output` port — count
**modeled pipeline ticks**, one per `INSTRUCTION_LOOP` iteration. The HLS
schedule spends several real clocks per iteration, so neither is a clock count,
and a CoreMark score computed from `rdcycle` on these cores is idealised rather
than measured.

The obvious fix — give the core a `core_active` output pin and gate an external
counter with it — does not work, and the reason is worth knowing:

- **Without `volatile`**, the writes to that pin are dead stores. Vitis
  constant-folds the whole port to `assign core_active = 1'd0`.
- **With `volatile`**, HLS guarantees only the *order* of volatile accesses, not
  their placement relative to real work. It schedules all of them into the final
  states, so the pin rises after the program has already finished.

So the gate lives in `hls_bram_glue{,_lanes}.v`, which derives it by watching the
memory ports: it goes high on the **first instruction fetch** and low on the
**HTIF `tohost` write** (an odd value to word `0x400` of dmem, which is
`0x80001000` — the same condition the run scripts poll for). That is independent
of HLS scheduling, stops the counter on the exact cycle the program finishes, and
brackets exactly the region the Ibex SoC measures — which is what makes the two
cores' counts comparable at all.

The `arm` input lets the host allow a new run; the counter clears on the rising
edge of the gate, so each measurement is independent, and freezes on the falling
edge so the final value survives for JTAG readback.

## Reading the counter over JTAG

The AXI GPIO is configured all-inputs, dual channel, 32 bits each. After the run
completes, read both halves and combine:

```tcl
set cyc_lo [mrd -value [expr {$GPIO_BASE + 0x0}]]   ;# cycles[31:0]
set cyc_hi [mrd -value [expr {$GPIO_BASE + 0x8}]]   ;# cycles[63:32]
set cycles [expr {($cyc_hi << 32) | ($cyc_lo & 0xFFFFFFFF)}]
```

A single 32-bit channel is enough only for short runs — at 100 MHz it wraps
after about 43 s, and a valid CoreMark run is at least 10 s — so the full 64-bit
readout is what the run scripts use.

## One gotcha worth repeating

`build_hls_bitstream.tcl` writes a bitstream **even when timing fails**
(`launch_runs -to_step write_bitstream` is unconditional), and a rebuild at the
same clock overwrites the file in place. A build log saying a clock met timing
does not prove the `.bit` currently on disk came from that build. Check
timestamps and the timing report, not just the result row.
