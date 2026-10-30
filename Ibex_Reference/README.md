# Ibex reference SoC

A minimal lowRISC [Ibex](https://github.com/lowRISC/ibex) SoC for the AMD KCU116
(`xcku5p-ffvb676-2-e`), built so that Ibex and the HLS cores in this repository
run **the same binaries, out of the same kind of memory, measured by the same
cycle counter**. It is the hand-written-RTL baseline the paper compares against.

## The Ibex core itself is not in this repository

Only the SoC written for this project is here. Ibex is pinned by commit in
[`scripts/sources.tcl`](scripts/sources.tcl):

```
lowRISC/ibex @ 7b5df75a041affe56e8c235260f98a09b3319008   (master, 2026-08-11)
```

There are no modern Ibex release tags, so the commit is the pin. Clone it next to
this folder as `ibex/` — that is where `sources.tcl` looks:

```bash
git clone https://github.com/lowRISC/ibex
cd ibex && git checkout 7b5df75a041affe56e8c235260f98a09b3319008
```

`sources.tcl` then pulls the Ibex RTL plus the `prim` cells it needs, taking
`prim_ram_1p` from the **Xilinx** flavour and deliberately leaving the generic
one out so there is no duplicate module.

## Contents

| Path | Role |
|---|---|
| `rtl/ibex_soc_top.sv` | Top level: clocking, reset, JTAG-to-AXI. |
| `rtl/ibex_soc.sv` | The core instance and its parameters. |
| `rtl/ibex_ram.sv` | 256 KB true-dual-port BRAM, 1-cycle latency. |
| `rtl/ibex_axi_slave.sv`, `rtl/ibex_soc_ctrl.sv`, `rtl/ibex_soc_pkg.sv` | AXI attachment, control/status, shared types. |
| `rtl/prim_clock_gating.sv` | Local override of the upstream primitive. |
| `rtl/cycle_counter.v` | **The same counter module the HLS flow uses.** |
| `constraints/kcu116_ibex.xdc` | Pin constraints. |
| `scripts/build_bitstream.tcl` | Non-project build flow. |
| `scripts/mmcm_solve.tcl` | Solves MMCM settings for an arbitrary core clock. |
| `scripts/sources.tcl` | Source list and the Ibex commit pin. |
| `scripts/program.tcl`, `scripts/load_bin.tcl`, `scripts/diag/` | Programming, image loading, JTAG diagnostics. |
| `sw/run_benchmarks_ibex.tcl`, `sw/run_coremark_ibex.tcl` | The benchmark and CoreMark sweeps. |

## Core configuration

Chosen to match the HLS cores, not to flatter either side:

| Parameter | Value |
|---|---|
| `RV32M` | `RV32MNone` — no hardware multiply, matching `ENABLE_M_EXTENSION = false` |
| `RV32B` | `RV32BNone` |
| `ICache` | `0` — no caches on any core here |
| `RegFile` | `RegFileFPGA` |
| `BranchTargetALU`, `WritebackStage` | `0` |
| `PMPEnable`, `SecureIbex`, `ICacheECC`, `ICacheScramble` | `0` |

## Building and running

```
vivado -mode batch -source scripts/build_bitstream.tcl
vivado -mode batch -source scripts/build_bitstream.tcl -tclargs 150
```

The first argument is the core clock in MHz (default 100). `mmcm_solve.tcl`
solves for the VCO as well as the output divider, which yields 676 distinct
frequencies between 125 and 260 MHz with a worst-case neighbour gap of 1.8 MHz —
fine enough to binary-search for F<sub>max</sub> rather than sampling a handful
of coarse points. The original fixed 1200 MHz VCO only reached frequencies of the
form 9600/k, so 141 MHz, for example, could not be built at all.

Outputs land in `build/`: `ibex_soc_top.bit` plus timing and utilisation
reports.

Programming the board and running the benchmarks needs **no license**; rebuilding
the bitstream needs Vivado.

## What was matched, and what could not be

**Matched deliberately**

- **One binary, both core families.** `crt0.S` has two entry points:
  `0x80000000` for the HLS cores (the ELF entry) and `0x80000080` for Ibex,
  whose reset vector is fixed at `boot_addr_i + 0x80`.
- **Memory.** 256 KB of on-chip BRAM, single-cycle, no caches, on every core.
- **Run boundary.** First instruction fetch through the HTIF `tohost` write at
  `0x80001000`, detected in hardware on both sides.
- **Cycle measurement.** The same `cycle_counter.v` module, gated over the same
  region.
- **Program load and result readback.** JTAG-to-AXI, `dow -data`, on both.
- **Implementation effort.** The same three implementation flows were screened
  on every core and the best chosen per core on worst-negative-slack. See
  [`../RESULTS.md`](../RESULTS.md).

**Could not be matched — state this if the numbers are written up**

- **Ibex always implements the C extension.** There is no way to configure it
  out. An `-march=rv32i` image never issues a compressed instruction, so the
  executed instruction streams are identical and **cycle counts are
  unaffected** — but the Ibex LUT count carries a decoder the HLS cores do not
  have. The area comparison is therefore not tight, and it is not tight in our
  favour.
- **The flows are not identical tool invocations.** Vivado's named strategies
  exist only in the project flow, which the HLS cores use; this Ibex build is a
  non-project script where each step takes its own directive and the legal names
  differ per step. They are the closest available equivalents.
- **`mcycle` is not comparable.** It is exact on Ibex and counts modeled
  pipeline ticks on the HLS cores. Only the external counter is comparable.
  Retired-instruction counts are exact on all three.
