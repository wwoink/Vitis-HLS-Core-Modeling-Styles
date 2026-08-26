# Core sources — what each file is

One canonical source per core. Everything else is in `archive/` (moved, never
deleted). Written 2026-08-25 after a consolidation pass, because several cores
had drifted apart in name while converging in content, and a set of benchmark
results ended up attributed to the wrong core as a result.

## The cores that matter

| core | file | style | memory | II | one loop iteration = |
|---|---|---|---|---|---|
| **Pipelined (structural)** | `Pipelined_Core/src/pipelined_core.cpp` | describes the hardware: IF/ID..MEM/WB registers, forwarding muxes, hazard detect, flush | on-chip `ap_memory` | **2** | one modeled *cycle* |
| **Algorithmic (in-order baseline)** | `Algorithmic_Core/src/algorithmic_core.cpp` | describes the algorithm; HLS discovers the pipeline | on-chip `ap_memory` | **6–7** | one retired *instruction* |
| **Tomasulo (out-of-order)** | `Algorithmic_Core/src/tomasulo_pipelined.cpp` | dynamic scheduling + ROB, dual-port dmem | on-chip `ap_memory` | **4** | one retired *instruction* |

`pipelined_core.cpp` was `onchip_core_debug.cpp`. It is the file every hardware
and simulation result in this project came from; the rename is the only change.

## Reading those II numbers

**They are not directly comparable**, because a loop iteration means different
things. For the algorithmic and Tomasulo cores one iteration retires one
instruction, so II *is* cycles-per-instruction. For the pipelined core one
iteration is a modeled cycle, so its real CPI is II x modeled-CPI — measured at
**2.2–2.7** in RTL simulation, not 2.0.

On that footing:

| core | real CPI |
|---|---|
| Ibex (reference RTL) | ~1.6 |
| Pipelined HLS | 2.2–2.7 |
| Tomasulo | 4.0 |
| Algorithmic (in-order baseline) | 6–7 |
| Global_Core_Revised (`m_axi`/DDR) | 33 |

The in-order baseline against the structural pipelined core is roughly a **3x
gap**, which is the point the algorithmic core exists to make: it establishes
what "just write the algorithm" costs before the pipeline was built by hand.

## Correction to the existing benchmark spreadsheet

The table headed *"Algorithmic Implementation With Onchip Memory"* (CPI
4.00000428, 4.00008373, …) was produced by **`tomasulo_pipelined.cpp`**, not by
the algorithmic core. The evidence: its loop is named `MAIN`, which appears only
in the Tomasulo sources, and `Algorithmic_Core/hls/syn/report/csynth.rpt` records
`MAIN` at II = 4 — matching that near-constant 4.00 exactly. `algorithmic_core.cpp`'s
loop is `INSTRUCTION_LOOP` and it synthesises at II 6–7.

That row should be relabelled Tomasulo, and the algorithmic core still needs its
own row. Note also that the Tomasulo build reported **timing slack −4.66 ns** and
did not meet its target, so its 311.72 MHz is an estimate from a design that
failed timing.

## Archived

`archive/` under each project. Nothing deleted.

**`Pipelined_Core/src/archive/`**
- `core.cpp`, `core_backup.cpp`, `debug_core.cpp`, `debug_core_dataflow.cpp` —
  the earlier `m_axi`/DDR cores, superseded by the on-chip rework. The variable
  AXI latency in these is what forced II = 169.
- `onchip_core.cpp` — near-duplicate of the canonical core, without `core_active`.
- `onchip_core_bytelane.cpp`, `onchip_core_reorder.cpp` — experiments.
- `onchip_core_debug - Backup.cpp` — backup.

**`Algorithmic_Core/src/archive/`**
- `core.cpp`, `core_backup.cpp`, `debug_core.cpp` — **byte-identical copies** of
  the files in `Pipelined_Core/src`. Having the same core under the same name in
  two projects was a large part of the confusion.
- `tomasulo/tomasulo_core.cpp` — monolithic textbook Tomasulo, pinned at II = 24.
- `tomasulo/tomasulo_dataflow.cpp` — `hls::task` streaming variant.
- `tomasulo/tomasulo_rob.cpp` — Tomasulo + ROB + speculation.

## Which config builds what

| config | builds |
|---|---|
| `Pipelined_Core/hls_config.cfg` | `src/pipelined_core.cpp` |
| `Pipelined_Core/hw/sim/hls_verify.cfg` | same, synthesis-only (no testbench) |
| `Algorithmic_Core/hls_config.cfg` | `src/algorithmic_core.cpp` |
| `Algorithmic_Core/hls_algorithmic.cfg` | same, synthesis-only, absolute paths |

`Global_Core_Revised` is a separate older project (`m_axi`, II = 33) and is not
part of the three-core comparison.

## Note on `RAM_SIZE`

`Algorithmic_Core/include/core.h` was reduced from 1 MiB to **256 KB**
(65536 words) to match the pipelined core and the Ibex SoC. At 1 MiB, imem+dmem
needs 512 BRAM36 and xcku5p has 480 — it does not fit. The original is kept as
`core.h.bak`.
