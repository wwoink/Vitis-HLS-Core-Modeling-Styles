# Measured results

Board: AMD KCU116, `xcku5p-ffvb676-2-e`, Vivado 2026.1. Two lab sessions:
**2026-09-04** (12 runs — Ibex, pipelined cycle-optimized, algorithmic) and
**2026-09-21** (30 runs — the cycle-optimized core again as a control, plus the
area-optimized core at two scheduling targets). All as expected.

Everything here is a hardware measurement unless a line says otherwise. Where a
figure is an HLS estimate or an RTL simulation it is marked, because HLS
estimates differ from post-route reality by up to a factor of two and that
difference is itself one of the paper's findings.

## The configurations

| Label | Source | Branches resolve in | Data memory | Core ID |
|---|---|---|---|---|
| **cycle-opt.** | `Pipelined_Cycle_Optimized/src/pipelined_core.cpp` | decode | four byte lanes | `0xC0DE0003` |
| **area-opt.** | `Pipelined_Area_Optimized/src/core.cpp` | execute | one 36-bit strobe port | `0xC0DE000B` |
| algorithmic | `Algorithmic_Style_Core/src/algorithmic_core.cpp` | — (behavioural) | one 32-bit port | `0xC0DE0002` |
| Ibex | `Ibex_Reference/` | — (RTL) | true dual-port BRAM | `0x1BE00116` |

The area-optimized core was also built at an 8 ns HLS target (**ram8**,
`0xC0DE000A`, 2,226 LUT / 1,736 FF, 256 MHz). Same C source, same switch set,
tighter schedule: **cycle-identical to ram9 on every workload**, which is what
one source at two scheduling targets must be. The paper reports the 9 ns build
(ram9); ram8 figures appear here only where they differ.

## What is measured, and how

All cores execute **byte-identical binaries** from **256 KB of single-cycle
on-chip memory with no caches**, and are measured by **the same cycle-counter
module** (`hw/rtl/cycle_counter.v`), gated over the same region: first
instruction fetch through the HTIF `tohost` write.

Two measurement points, because they answer different questions:

- **100 MHz pass** — every core at one clock. Cycle counts are
  clock-independent, so this is the pass that makes the architectures
  comparable.
- **F<sub>max</sub> pass** — each core at the highest clock it closes timing at.
  Execution time is cycles / clock and these designs do not reach the same
  clock, so this is the pass that answers "which is fastest when each is built
  as well as it can be".

F<sub>max</sub> is **measured**, by building at successive clocks until timing
fails, under the implementation flow that gave that core the most slack. It is
not implied from slack at 100 MHz, which understates the truth by 34–42%.

## Headline

| | cycle-opt. | **area-opt.** | Ibex |
|---|---:|---:|---:|
| LUT (post-route, core only) | 5,702 | **1,980** | 1,940 |
| FF | 3,004 | 1,595 | **702** |
| F<sub>max</sub> | 226 MHz | 250 MHz | 242 MHz |
| suite cycles @ 100 MHz | **842,339** | 924,428 | 1,086,465 |
| suite time @ own F<sub>max</sub> | 3.727 ms | **3.698 ms** | 4.490 ms |
| vs Ibex, time | 0.830× | **0.824×** | 1.000× |
| CoreMark/MHz | **0.971** | 0.911 | 0.915 |
| CoreMark @ own F<sub>max</sub> | 11.39 s | **10.98 s** | 11.30 s |
| dhrystone CPI | **1.274** | 1.432 | — |

Two results, and they are different claims:

- **The cycle-optimized core wins on time** — 22.5% fewer cycles than Ibex at a
  shared clock, 17.0% faster on the suite — while clocking *lower* (226 against
  242 MHz). It costs about 2.9× the LUTs.
- **The area-optimized core wins on both, at parity on LUTs.** 1,980 LUT against
  Ibex's 1,940, and 18% faster on the suite. The register file moved into LUT-RAM
  and branches moved to execute: 65% fewer LUTs and 47% fewer flip-flops than the
  cycle-optimized core, 24 MHz faster, for 9.7% more cycles.

**What does not hold.** The area-optimized core still uses **2.3× Ibex's
flip-flops** (1,595 against 702), and on CoreMark it is fractionally *behind*
Ibex per cycle (0.911 against 0.915, a 0.4% deficit) — it wins that workload only
on wall clock, because 250 MHz outruns 242. The honest summary against Ibex is:
at parity on CoreMark per cycle, ahead on wall-clock CoreMark by 3%, ahead on the
suite by 18%, at parity on LUTs, behind on flip-flops.

## Pass 1 — cycles at 100 MHz

Architecture only; the clock is common, so cycles are directly comparable.

| benchmark | Ibex | **cycle-opt.** | **area-opt.** | algorithmic |
|---|---:|---:|---:|---:|
| vvadd | 6,409 | **4,442** | 4,905 | 15,887 |
| median | 10,821 | **7,769** | 8,826 | 25,215 |
| towers | 7,223 | **4,620** | 4,853 | 16,507 |
| multiply | 34,141 | **27,650** | 33,829 | 85,855 |
| memcpy | 50,676 | **32,154** | 34,675 | 118,491 |
| qsort | 221,242 | **180,627** | 199,335 | 539,283 |
| rsort | 272,603 | **204,506** | 210,127 | 762,563 |
| dhrystone | 483,350 | **380,571** | 427,878 | 1,195,015 |
| **TOTAL** | **1,086,465** | **842,339** | **924,428** | **2,758,816** |
| **vs Ibex** | 1.000× | **0.775×** | **0.851×** | 2.539× |

Whole-program CPI: cycle-opt. 1.07–1.34, area-opt. ~1.21–1.43, Ibex 1.43–1.75,
algorithmic ~4.00. Retired instructions are the same programs throughout
(suite totals 689,632 and 689,636).

Every one of these matched the build machine's full-SoC RTL simulation **to the
cycle**, and the cycle-optimized control reproduced its 9-04 run exactly.

The 9-21 run sheet warned that a broken write-strobe memory still passes by exit
code while reporting wrong cycle counts — a strobe-ignoring memory ran dhrystone
in 282,071 cycles in simulation and "passed". Exact cycle agreement on all eight
rules that out.

## Pass 2 — each core at its own measured F<sub>max</sub>

| benchmark | **cycle-opt.** 226 MHz | **area-opt.** 250 MHz | Ibex 242 MHz | algorithmic 239 MHz |
|---|---:|---:|---:|---:|
| vvadd | 19.65 µs | **19.62** | 26.48 | 66.47 |
| median | **34.38** | 35.30 | 44.71 | 105.50 |
| towers | 20.44 | **19.41** | 29.85 | 69.07 |
| multiply | **122.35** | 135.32 | 141.08 | 359.23 |
| memcpy | 142.27 | **138.70** | 209.40 | 495.78 |
| qsort | 799.23 | **797.34** | 914.22 | 2,256.41 |
| rsort | 904.89 | **840.51** | 1,126.46 | 3,190.64 |
| dhrystone | **1,683.94** | 1,711.51 | 1,997.31 | 5,000.06 |
| **TOTAL** | **3,727.2 µs** | **3,697.7 µs** | **4,489.5 µs** | **11,543.2 µs** |
| **vs Ibex** | 0.830× | **0.824×** | 1.000× | 2.571× |

The two pipelined configurations are within 0.8% of each other overall and split
per benchmark: the area-optimized core's higher clock wins where branches are
sparse (`rsort`, `towers`, `memcpy`), and the cycle-optimized core's one-cycle
branch wins where they are dense (`dhrystone`, `multiply`, `median`). At 8 ns the
area-optimized source reaches 256 MHz and 3,611.0 µs, which is faster than both.

Cycle counts came out identical between pass 1 and pass 2 on every core, which is
the check that the tighter timing did not corrupt anything.

## F<sub>max</sub>, and why the build flow is reported

Three implementation flows were screened on **every** core at a probe clock near
its edge; the best per core was chosen on worst-negative-slack, and that flow was
then bisected. Offering the same menu to every core is what makes per-core
selection fair.

| core | F<sub>max</sub> | winning flow | bracket |
|---|---:|---|---|
| cycle-optimized | **226 MHz** | `Performance_NetDelay_high` | 226 met (+0.017 ns), 228 failed |
| area-optimized (ram9, 9 ns) | **250 MHz** | `Performance_ExtraTimingOpt` | 250 met (+0.039 ns), 251 failed |
| area-optimized (ram8, 8 ns) | 256 MHz | `Performance_NetDelay_high` | 256 met (+0.043 ns), 257 failed |
| algorithmic | **239 MHz** | `Performance_NetDelay_high` | 239 met (+0.029 ns), 244 failed |
| Ibex | **242 MHz** | `ExtraTimingOpt` / `AggressiveExplore` | 242 met (+0.003 ns), 243 failed |

**The best flow is not the same for every design, and that is a result.** The
cycle-optimized and algorithmic cores want net-delay-aware placement and reject
extra timing optimisation outright (−0.327 and −0.136 ns at their probe clocks);
Ibex is the exact opposite, and the flow that wins on both of those fails for it.
The HLS cores are routing-dominated — 71% of the cycle-optimized core's critical
path is wire — so better net-delay estimation during placement is worth more than
more optimisation effort on logic.

The sweep moved every core up by a similar amount, so the conclusions do not
depend on the build flow — a robustness result rather than a disappointment.

The flows are not identical tool invocations between the HLS and Ibex columns:
Vivado's named strategies exist only in the project flow, and the Ibex build is
a non-project script where each step takes its own directive and the legal names
differ per step. They are the closest available equivalents, not "the same
strategy".

## Area

Post-route, scoped to the core instance only (`report_utilization -cells` on the
`riscv_step_0` cell, or `u_ibex` for Ibex): no BRAM controllers, interconnect,
JTAG bridge, clock wizard or BRAM glue. From the **100 MHz default-flow** build,
which is the basis every area number in this project uses.

| Core | LUT | FF | LUTRAM | DSP | BRAM | F<sub>max</sub> | CPI (dhrystone) |
|---|---:|---:|---:|---:|---:|---:|---:|
| pipelined, cycle-opt. | 5,702 | 3,004 | 0 | 0 | 0 | 226 MHz | **1.274** |
| **pipelined, area-opt. (ram9)** | **1,980** | **1,595** | 40 | 0 | 0 | 250 MHz | 1.432 |
| pipelined, area-opt. (ram8) | 2,226 | 1,736 | 40 | 0 | 0 | 256 MHz | 1.432 |
| algorithmic | 6,327 | 3,140 | 0 | 0 | 0 | 239 MHz | ~4.00 |
| Ibex (same board, same flow) | 1,940 | 702 | 40 | 0 | 0 | 242 MHz | — |

No HLS core uses a DSP or a block RAM: `ENABLE_M_EXTENSION` is false, so no
multiplier or divider is generated. Both the area-optimized core and Ibex spend
40 LUTs as memory on their register files.

Note that the algorithmic core is **larger** than either pipelined configuration
as well as roughly four times slower. Describing the pipeline explicitly did not
cost area here; leaving the scheduler to infer it did.

Two things to keep in mind when reading the area comparison against Ibex, both of
which cut against us and are stated for that reason:

- **The AXI-lite asymmetry.** Our cell includes the HLS IP's AXI-lite control
  block (`max_cycles`, `cycles_output`, `entry_pc`, …); the Ibex `u_ibex` cell
  does not include an equivalent. Measured post-route, that block is ~155 LUT /
  216 FF, so the area-optimized core's like-for-like figure is about
  **1,825 LUT / 1,379 FF**.
- **Ibex always implements the C extension.** There is no way to configure it
  out. An `-march=rv32i` image never issues a compressed instruction, so the
  executed instruction streams are identical and cycle counts are unaffected —
  but the Ibex LUT count carries a decoder the HLS cores do not have. **Do not
  read the area comparison as tight.**

## CoreMark, ITERATIONS=2500

All runs report the reference CRCs (`seedcrc 0xe9f5`, `crclist 0xe714`,
`crcmatrix 0x1fd7`, `crcstate 0x8e3a`), `Correct operation validated`, no
`should be` line, and exceed the CoreMark 10 s minimum at every clock.

| core | TRUE cycles | CoreMark/MHz | @100 MHz | @F<sub>max</sub> | iter/s @F<sub>max</sub> |
|---|---:|---:|---:|---:|---:|
| pipelined, cycle-opt. | 2,573,495,642 | **0.971** | 25.73 s | 11.39 s | 219.5 |
| **pipelined, area-opt. (ram9)** | 2,744,033,719 | 0.911 | 27.44 s | **10.98 s** | **227.8** |
| pipelined, area-opt. (ram8) | 2,744,033,719 | 0.911 | 27.44 s | 10.72 s | 233.2 |
| Ibex | 2,733,615,143 | 0.915 | 27.34 s | 11.30 s | 221.3 |
| algorithmic | 7,466,317,259 | 0.335 | 74.66 s | 31.24 s | 80.0 |

**CoreMark splits the opposite way from the benchmark suite, and that is worth
stating plainly rather than as a clean win.** The cycle-optimized core leads Ibex
per cycle (0.971 against 0.915) and essentially ties on wall clock. The
area-optimized core is the reverse: 0.4% *behind* Ibex per cycle, 3% ahead on
wall clock.

## Precise traps — one result that is not a benchmark

`Benchmarks/tests/trapchk2.riscv` checks that an `ECALL` successor runs exactly once,
an `MRET` successor never, and a wrong-path `csrrs` leaves no trace.

| test | cycle-opt. *(as measured)* | area-opt. |
|---|---|---|
| `aluchk` (4,640 ALU vectors) | PASS | PASS |
| `trapchk2` | **FAIL, exit 1** | PASS |

On the bitstream that was measured, the cycle-optimized core **failed** this on
silicon: trap and `MRET` redirects are taken from the registered EX/MEM stage one
modeled cycle late, and the instruction behind the trap had already been executed
and committed. It shows up directly in the instruction count — 55 retired on
`trapchk2` against the area-optimized core's 53, the two duplicate commits.

**The source in this repository contains the fix** (execute treats ID/EX as
invalid when EX/MEM holds a taken trap or `MRET`; squashing the result afterwards
is not enough, because `execute()` writes CSRs directly). The fix was added after
the 9-21 lab session, so no bitstream behind the tables above carries it. **No
published number changes**: no benchmark takes that path in its measured region,
all eight retire identical cycles and instructions, and the area cost is noise
(+4 FF, −38 LUT) with `II` unchanged. A bitstream rebuilt from this source passes
`trapchk2`.

## C-simulation cross-check against silicon

Verified **2026-10-30** by running the eight benchmarks in Vitis HLS C
simulation, from the sources in this repository, and comparing the testbench
cycle count against Pass 1 above. **All sixteen runs report `PASS`** (exit code
0).

| benchmark | cycle-opt. C sim | hardware | Δ | area-opt. C sim | hardware | Δ |
|---|---:|---:|---:|---:|---:|---:|
| vvadd | 4,444 | 4,442 | +2 | 4,907 | 4,905 | +2 |
| median | 7,771 | 7,769 | +2 | 8,828 | 8,826 | +2 |
| towers | 4,622 | 4,620 | +2 | 4,855 | 4,853 | +2 |
| multiply | 27,652 | 27,650 | +2 | 33,831 | 33,829 | +2 |
| memcpy | 32,156 | 32,154 | +2 | 34,677 | 34,675 | +2 |
| qsort | 180,629 | 180,627 | +2 | 199,337 | 199,335 | +2 |
| rsort | 204,508 | 204,506 | +2 | 210,129 | 210,127 | +2 |
| dhrystone | 380,573 | 380,571 | +2 | 427,880 | 427,878 | +2 |

**The difference is exactly +2 on every benchmark, on both configurations**,
which is what it should be. The C testbench counts loop iterations from the call
to the return; the hardware counter is gated by the BRAM glue, which raises the
gate on the first instruction fetch and drops it on the HTIF `tohost` write — two
iterations narrower, at both ends, independent of the workload. A constant offset
is the signature of a bracket difference; anything workload-dependent would mean
the C model and the silicon disagree.

Because both cores run at `II = 1`, one loop iteration is one FPGA clock, so this
also confirms that the modeled cycle count *is* the clock count. That is the
property the whole modeling style is for, and it is the reason the same table
cannot be built for the algorithmic core, whose iteration costs about four clocks.

## Two numbers that are not comparable, and why

- **`mcycle` means different things.** Retired-instruction counts are exact on
  every core. On the HLS cores `mcycle` (and the IP's `cycles_output`) counts
  **modeled pipeline ticks**, not clock cycles. Only the external hardware
  counter gives real clocks. A CoreMark score computed from `rdcycle` on an HLS
  core is idealised and is not a score.
- **The archived II=2 revision figures** in `RESULTS_ARCHIVE.md` were taken with
  the **stock** riscv-tests binaries and an AXI/DRAM back end. Different
  workload, different instruction counts — they are not comparable with anything
  above.

## Reproducing

`Benchmarks/rv32ui-p-benchmarks/run_benchmarks_hls.tcl` and
`Ibex_Reference/sw/run_benchmarks_ibex.tcl` drive the benchmark sweeps over JTAG;
`Benchmarks/coremark/port_riscv/run_coremark.tcl` drives CoreMark. **PASS means
exit code 0** — each benchmark `main()` returns `verify()`, so zero means every
output matched the reference. A numeric result is the 1-based index of the first
mismatching element; 255 means the run trapped, and `mcause`/`mepc` are printed
with it.

Compare the **`TRUE cycles`** figure between cores, never the `idealized` one.
