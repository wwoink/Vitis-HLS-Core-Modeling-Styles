# What is in this repository, and what is not

## Verified on 2026-10-30

Before this folder was considered ready:

- All three core components **build and run C simulation from these files**, in a
  copy of this folder with nothing else on the path. The eight benchmarks report
  `PASS` on both pipelined configurations — sixteen runs — and each reproduces
  *its own* published hardware cycle counts exactly, offset by a constant +2. See
  the cross-check table in [`RESULTS.md`](RESULTS.md).
- **`Generality/` runs too, from a copy with no absolute paths left in it.** AES
  passes the FIPS-197 C.1 known-answer vector in all seven description variants
  and in both modes, and every variant also reproduces the behavioural
  all-block checksum for its mode — a stronger check, since C.1 alone only
  exercises block 0, which with a zero IV is identical in ECB and CBC. RSA
  passes in the behavioural, behavioural-inner and explicit-mem styles. Both Python model checkers reproduce their transition counts, and
  re-running the two config generators reproduces all 67 RSA configs
  byte-for-byte.
- Each core source is **byte-identical** to the research tree it came from.
- Every path named in these documents resolves.
- Each core links against the testbench its `hls_config.cfg` names, checked by
  comparing the actual `riscv_step` parameter list rather than by grepping for
  port names — which is the check that would have caught the mismatch described
  below.
- No build directories, logs, objects, backups, bitstreams or files over 5 MB.
- 339 files, 10 MB, and nothing shipped here is excluded by `.gitignore`.


This repository is assembled from a much larger research tree by
`hw/sim/build_public_repo.sh` in that tree. It is **generated**, so the right
place to fix anything structural is the generator, not these files.

The rule applied throughout: **sources only, and only for what the paper
reports.** No build directories, no logs, no bitstreams, no object files, no
backup copies, and no research variant the paper does not describe.

## The cores

The paper reports the pipelined style in **two configurations**, and both are
here. They are not alternatives to choose between — the paper presents them as
separate columns, and neither dominates.

| Included | Why |
|---|---|
| `Pipelined_Cycle_Optimized/src/pipelined_core.cpp` | **Cycle-optimized.** Branches resolve in decode; byte-lane data memory; `II = 1`; core ID `0xC0DE0003`. Lowest CPI (1.274). |
| `Pipelined_Area_Optimized/src/core.cpp` + its section headers | **Area-optimized, and the final iteration.** Branches resolve in execute, which reaches `II = 1` with an ordinary single-port data memory — no byte lanes — and allows a LUT-RAM register file. 1,980 LUT at 250 MHz; core ID `0xC0DE000B`. |
| `Pipelined_Cycle_Optimized/src/pipelined_core_ii2_wordport.cpp` | The earlier word-port `II = 2` revision, core ID `0xC0DE0001`, kept because the paper describes the progression. |
| `Algorithmic_Style_Core/src/algorithmic_core.cpp` | The behavioural baseline, core ID `0xC0DE0002`. |
| `Ibex_Reference/rtl/` | The SoC wrapper written for this project. |
| `Generality/crypto/` | AES-128 **encryption** (no decryption path: forward S-box, `xtime` only, ascending key schedule), ECB and CBC, in seven descriptions sharing one round function: behavioural, the folded explicit baseline, three transition-count variants, and the pipelined point with its measured negative. The design that shows the method's split — a win on CBC, and on ECB a loss while folded, parity once not. |
| `Generality/rsa/` | RSA private-key modular exponentiation, written both ways, 55 measured configurations. **A negative result**, and the one the rule predicted in advance. |

The `Generality/` configs and drivers in the research tree hardcode absolute
paths (`I:/Vitis_Files/Pipeline_Tests/Generality/...`). All 89 configs,
`run.sh`, both collectors and both config generators are **rewritten here to be
relative**, so the study runs from wherever it is cloned. `run.sh` takes
`VITIS_BIN` from the environment instead of hardcoding `C:/Xilinx/2025.1`.

The area-optimized core is **one configurable source**, not a fork: the switches
live in its `src/config.h` and the published set is in its `hls_config.cfg`
(`CFG_RESOLVE_BRANCH_IN_EX`, `CFG_REGFILE_RAM`, `CFG_DMEM_IMPL=1` for the
write-strobe memory, plus the area cuts). With every switch off it reproduces the
original verified core. Two switches exist and are deliberately **not** set:
`CFG_AREA_CUT_DECODE_ONCE` (measured, no benefit at `II = 1`) and
`CFG_AREA_CUT_NO_REGFILE_RESET` (invalid once the register file is a RAM).

## What this replaced

The previous contents of the public repository were generated on **2026-08-25**
and were wrong in three ways. All three are fixed here, and they are listed
because anyone who cloned the old version has the wrong design:

1. **`Pipelined_Cycle_Optimized/src/pipelined_core.cpp` was byte-identical to the
   archived word-port `II = 2` revision** — not the byte-lane `II = 1` core. The
   README presented it as "the pipelined core" and reported `II = 2` with
   RTL-simulated CPI of 2.15–2.68. The core the paper's headline numbers come
   from, with measured CPI 1.07–1.34 at 226 MHz, was absent.
2. **`Algorithmic_Style_Core/src/algorithmic_core.cpp` was the pre-RAM2P
   backup**, not the current source.
3. **`hw/rtl/` carried only `hls_bram_glue.v`.** The byte-lane core needs
   `hls_bram_glue_lanes.v`, so it could not have been built even if its source
   had been present.
4. **The testbench did not match the core.** The research tree still pairs
   `src/pipelined_core.cpp` (four `uint8_t*` data lanes) with
   `Testbench_elf.cpp` (one `uint32_t*` data port) in `hls_config.cfg` — a
   pairing left behind by the 2026-09-03 consolidation, which moved
   `ii1/pipelined_core_bytelane.cpp` into `src/` and left its testbench in
   `ii1/`. The two do not link: `ld.lld` reports an undefined `riscv_step` and C
   simulation never starts. This repository ships `Testbench_elf_lanes.cpp` with
   the byte-lane core and `Testbench_elf_wordport.cpp` with the `II = 2`
   revision, and each `hls_config.cfg` names the right one. **The research tree
   still needs this fix applied to its own `hls_config.cfg`.**

`hls_config.cfg` is also written with a trailing newline here, which the
research tree's copies lack. Appending a setting to a file that ends mid-line
joins the two silently; when the last line is `syn.file`, the core is never
compiled and every symbol in it comes back undefined.

The `Results` section of the README has been replaced by `RESULTS.md`, which
reports hardware measurements. The old section reported RTL simulation and said
hardware measurement was in progress; it has since completed.

`hw/README.md` and the header comment of `hw/rtl/cycle_counter.v` both described
gating the counter from a `core_active` pin on the core. That approach was
abandoned — it cannot work, and `hw/README.md` now explains why — and the gate
has lived in the BRAM glue since. Both have been rewritten against the RTL as it
actually is.

## Deliberately excluded

| Not included | Why |
|---|---|
| The upstream lowRISC Ibex core | Pinned by commit in `Ibex_Reference/scripts/sources.tcl` and cloned by the reader. Vendoring ~57 MB of someone else's repository is not this project's job. |
| Upstream EEMBC CoreMark | Same reasoning. `Benchmarks/coremark/port_riscv/` holds the RISC-V port written here; CoreMark itself is a separate clone. |
| The intermediate steps of the area work (`core_v2/`, `core_small/`, `core_merged/`, `core_strobe/`) | The staging posts between 5,702 LUT and 1,980 — one cut measured at a time. The published configuration is the end point and is here; the intermediate trees are a measurement record, not releasable designs, and the switches that produced each step are all present in `config.h`. |
| The `pipelined_cuts*`, `pipelined_compact`, `pipelined_rfram` and `pipelined_strb` build targets | Earlier points on the same sweep, kept in `hw/scripts/build_hls_bitstream.tcl` because the research tree's measured builds still refer to them. Their sources are not published, so those targets will fail here. The three targets that do build are listed in [`hw/README.md`](hw/README.md). |
| Bitstreams and lab bundles | Rebuildable from source, and not reviewable as artifacts. |
| `Image`, `kernel_dump.txt`, `load_linux.tcl`, Linux testbenches | An abandoned Linux-boot attempt, unrelated to anything the paper claims. |
| Build trees, `.Xil/`, `.cache/`, logs, Vivado crash dumps, `*.bak` / `*.pre*` copies | Generated or superseded. |
| The `.mem` and `.map` files beside each benchmark | RTL-testbench preload images and linker maps. Regenerated by `port/Makefile`; the `.riscv`, `.bin`, `.dump` and `_syms.tcl` files are the ones that matter. |

## Benchmarks

| Path | Provenance |
|---|---|
| `Benchmarks/rv32ui-p/` | Stock riscv-tests ISA compliance tests, unmodified. `unsupported Tests/` holds the ones excluded on purpose (`fence_i` needs I-cache invalidation this design does not implement). |
| `Benchmarks/rv32ui-p-benchmarks/` | The eight benchmarks, built from riscv-tests sources but **relinked** against the bare-metal runtime in `port/`. The README explains why the stock binaries cannot run here, and how to rebuild these. |
| `Benchmarks/coremark/port_riscv/` | The RISC-V CoreMark port. The checked-in binary is the `ITERATIONS=2500` build — at 2000 the faster cores finish inside CoreMark's 10 s minimum and the run is not valid. |
| `Benchmarks/tests/` | Two directed tests. `aluchk` exercises every ALU operation; `trapchk2` checks precise traps — that an `ECALL` successor runs exactly once, an `MRET` successor never, and a wrong-path `csrrs` leaves no trace. |

`spmv` is not included: it does not currently run on these cores.

## One thing to know before quoting a number

`pipelined_core.cpp` contains a correctness fix that the **bitstreams** behind
`RESULTS.md` do not. Trap and `MRET` redirects are taken from the registered
EX/MEM stage, one modeled cycle late, and the instruction behind the trap had
already been executed and committed by then — so one wrong-path instruction ran
after every `ECALL`, `EBREAK`, misaligned-access trap and `MRET`, including its
CSR side effects. The fix makes execute treat ID/EX as invalid when EX/MEM holds
a taken trap or `MRET`; squashing the result afterwards is not enough, because
`execute()` writes CSRs directly.

**No published number changes.** The benchmarks never trap, and all eight retire
identical cycles and instructions with the fix in place; its area cost is noise
(+4 FF, −38 LUT) and `II` is unchanged. It is called out here because the paper
claims precise traps, the fix is what makes that claim true, and `trapchk2`
fails on a build without it. If a bitstream is rebuilt from this source it will
pass `trapchk2` where the archived ones fail.
