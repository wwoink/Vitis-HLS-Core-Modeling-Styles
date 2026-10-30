# Vitis HLS core modeling styles

RV32I soft processor cores written for Xilinx Vitis HLS, built from the same ISA
and measured on the same board, differing in **how the hardware is described in
C++**:

- **Algorithmic style** — a behavioural interpreter. One instruction per loop
  iteration, no explicit pipeline; the scheduler is left to find overlap.
- **Pipelined style** — explicit architectural state. The pipeline registers are
  declared as variables that persist across iterations, so the loop body *is* one
  modeled processor cycle and the scheduler is asked only to meet `II = 1`.

The claim the paper makes is that the second style is worth the effort, and the
evidence is that the pipelined core beats a hand-written RTL reference
(lowRISC Ibex) on the same FPGA, with the same binaries, measured by the same
counter — on time at comparable area, and in its area-optimized configuration on
both at once. [`RESULTS.md`](RESULTS.md) has the measured numbers;
[`MANIFEST.md`](MANIFEST.md) records exactly what is in this repository and what
was deliberately left out.

## Repository Layout

| Path | What it is |
|---|---|
| `Pipelined_Cycle_Optimized/` | Pipelined style, **cycle-optimized** configuration (paper Section V). |
| `Pipelined_Area_Optimized/` | Pipelined style, **area-optimized** configuration — the final iteration (paper Section V and the area section). |
| `Algorithmic_Style_Core/` | The behavioural core (paper Section IV). |
| `Ibex_Reference/` | The KCU116 SoC built around lowRISC Ibex, the RTL baseline. The Ibex core itself is **not vendored** — it is pinned by commit and cloned (see that folder's README). |
| `hw/` | The KCU116 FPGA flow for all three HLS cores: block design, one `ap_memory`-to-BRAM glue per data-memory shape, the hardware cycle counter, pin constraints. |
| `Benchmarks/` | RISC-V ISA tests, the eight relinked benchmarks, CoreMark, and two directed tests. |
| `Generality/` | The two non-processor designs that test whether the method generalises: **AES-128** (ECB and CBC) and **RSA** modular exponentiation, each written both ways. See that folder's README — one is a win, one is a loss, and both are reported. |
| `RESULTS.md` | Measured results: cycles, CPI, area, F<sub>max</sub>, CoreMark. |
| `RESULTS_ARCHIVE.md` | Superseded measurements from the earlier AXI/DRAM back ends, kept for the design progression. |

Every core runs **byte-identical binaries** out of **256 KB of single-cycle
on-chip memory with no caches**, on an AMD KCU116 (`xcku5p-ffvb676-2-e`), and is
measured by **the same cycle-counter module** gated over the same region: first
instruction fetch through the HTIF `tohost` write.

One loop iteration of any of these cores is **one modeled processor cycle**, so
the synthesised II is real FPGA clocks per modeled cycle, and `II = 1` is what
makes the modeled CPI the true CPI.

## The two pipelined configurations

Both reach `II = 1`, and the paper reports both. They differ in **where branches
resolve**, and everything else follows from that.

| | cycle-optimized | **area-optimized** |
|---|---|---|
| Folder | `Pipelined_Cycle_Optimized/` | `Pipelined_Area_Optimized/` |
| Branches resolve in | decode | **execute** |
| Data memory | four byte-wide `ap_memory` ports sharing one word index | **one 36-bit port**, top 4 bits the byte-write strobe |
| Register file | 32 partitioned flip-flop registers | **two mirrored LUT-RAMs** |
| LUT / FF | 5,702 / 3,004 | **1,980 / 1,595** |
| F<sub>max</sub> | 226 MHz | **250 MHz** |
| Taken-branch penalty | 1 instruction | 2 instructions |
| dhrystone CPI | **1.274** | 1.432 |
| Core ID | `0xC0DE0003` | `0xC0DE000B` |
| BRAM glue | `hls_bram_glue_lanes.v` | `hls_bram_glue_strb.v` |

**Resolving branches in execute is what made the rest possible.** In the
cycle-optimized core, decode needs its operands in the same cycle, which puts
`if_id → decode → branch compare → next_pc → pc` in the loop-carried path. The
only way to hold `II = 1` under that constraint was to remove the *other* thing
in the path — the read-modify-write a sub-word store needs — by splitting the
data memory into four byte lanes so a store asserts only the lanes it writes.

Moving branch resolution to execute removes the recurrence instead of working
around it. Decode no longer consumes its operands immediately, so:

- `II = 1` holds with an ordinary **single-port** data memory. The byte-lane
  trick is no longer needed and is not used in the area-optimized core.
- A register-file read may cost a cycle, which lets the register file live in
  **LUT-RAM** instead of 1,024 flip-flops.

Together with a set of area cuts (one shared shifter, one shared ALU, sunk CSRs,
narrowed counters, a 1-bit trap-target flag) that takes the core from 5,702 LUT
to 1,980 — **65% smaller, 24 MHz faster** — at the cost of a two-cycle taken
branch, so CPI rises from 1.274 to 1.432. Which configuration wins on wall-clock
time depends on the workload, and `RESULTS.md` reports both.

The area-optimized core is **one configurable source**. The switches are in
`Pipelined_Area_Optimized/src/config.h` and the set that produces the
published build is in its `hls_config.cfg`; with every switch off, the same
source reproduces the original verified core.

### The earlier II=2 revision

`Pipelined_Cycle_Optimized/src/pipelined_core_ii2_wordport.cpp` is kept because the
paper describes the progression. It is the cycle-optimized core before the
byte-lane split: one 32-bit data port, `II = 2`, core ID `0xC0DE0001`, built with
`hw/rtl/hls_bram_glue.v`. Its measurements are in `RESULTS_ARCHIVE.md` and are
not comparable with anything current — different memory back end, different
benchmark binaries.
## Benchmarks

The `Benchmarks/` folder contains the compiled RISC-V binaries used to exercise both cores. These are **not hand-written** — the sources come directly from the official [riscv-software-src/riscv-tests](https://github.com/riscv-software-src/riscv-tests) repository. Nothing in this folder should be taken on faith; anyone can rebuild them from source using the steps below.

- `Benchmarks/rv32ui-p/` — the RV32UI ISA compliance tests (`rv32ui-p-add`, `rv32ui-p-lw`, `rv32ui-p-beq`, etc.), built from `riscv-tests/isa/`. **Stock riscv-tests output, unmodified.**
- `Benchmarks/rv32ui-p-benchmarks/` — the eight benchmarks (`dhrystone`, `median`, `memcpy`, `multiply`, `qsort`, `rsort`, `towers`, `vvadd`), built from `riscv-tests/benchmarks/` sources but **linked against the small bare-metal runtime in `port/`** rather than riscv-tests' own. See below for why.
- `Benchmarks/rv32ui-p-benchmarks/port/` — that runtime: `crt0.S`, `bm_runtime.c`, `link.ld`, `Makefile`, and a few freestanding header shims.
- `Benchmarks/rv32ui-p/unsupported Tests/` — tests that are not currently supported by this core (e.g. `rv32ui-p-fence_i`, which requires an instruction-cache-invalidation mechanism this design does not implement). Kept separate so it's clear these are excluded intentionally, not missing by accident.

### Why the benchmarks are relinked

A stock riscv-tests benchmark reports its results through a **16550 UART at `0x10000000`**, polling the transmitter-ready bit of the line-status register before every character. Neither core here has that UART, and neither can address it at all: both use on-chip memory through an `ap_memory` interface whose address port is a 16-bit **word** index, so `0x10000000` truncates back into the first few words of data memory. A stock benchmark completes its actual work, disappears into the print path, and never terminates.

That is not hypothetical, and it is worth stating plainly because **co-simulation can hide it**. The truncated address lands on whatever the image happens to hold at that word; if that value happens to have the ready bit set, the poll falls through and the run completes normally. Whether a stock benchmark finishes therefore depends on accidental memory aliasing — it can pass in cosim on one core and hang forever on another, from the same binary. That is not a basis for reported numbers.

The `port/` runtime removes the dependency rather than working around it:

- **No output at all.** Each benchmark's `main()` returns `verify()`'s result, and `crt0.S` passes that to the HTIF `tohost` word at `0x80001000` — the completion mechanism both cores already implement. **`PASS` means exit code 0**, i.e. every output element matched the reference. A non-zero value is the 1-based index of the first mismatch.
- **`setStats()` captures `mcycle`/`minstret` into globals** (`bm_cycles`, `bm_instret`, `bm_instret_total`) instead of printing them, so instruction counts are read back over JTAG after the run.
- **A trap handler** records `mcause`/`mepc` and exits with code 255, so a fault is a distinct result rather than a hang.
- **riscv-tests' own `memcpy`/`memset` are kept verbatim** (see the header of `bm_runtime.c`). The `memcpy` benchmark exists specifically to measure that routine, and substituting a naive byte loop would change what is being benchmarked.
- **`link.ld` places the stack inside the 256 KB on-chip region.** riscv-tests' script puts it 32 MB up, which only worked here through the same address truncation described above.

Two build settings differ from a default riscv-tests build and both lower the absolute instruction counts relative to a stock run: `-DPREALLOCATE=0` (riscv-tests otherwise runs the kernel an extra, untimed time) and the stubbed `printf` (number formatting pulls in `__udivdi3`/`__umoddi3`). Cycles-per-instruction is essentially unaffected; raw counts are not comparable with a stock build.

### Reproducing the Benchmarks

These steps were run on Ubuntu under WSL. Any Linux environment (native or WSL) should work the same way.

**1. Install the RISC-V GNU toolchain**

```bash
sudo apt-get update
sudo apt-get install -y gcc-riscv64-unknown-elf
```

This installs the Ubuntu-packaged `riscv64-unknown-elf-gcc` (13.2.0 at the time this was written), a multilib toolchain — the "64" in the name refers to the default target, not a restriction. Confirm the RV32 targets are available:

```bash
riscv64-unknown-elf-gcc -print-multi-lib
```

You should see `rv32i/ilp32`, `rv32ia/ilp32`, and `rv32im/ilp32` in the list; that's what riscv-tests uses to build the `rv32ui-p-*` binaries in this repo. (Building the toolchain from source via [riscv-gnu-toolchain](https://github.com/riscv-collab/riscv-gnu-toolchain) also works and produces the same multilib set, if the apt package isn't available on your distro.)

**2. Install riscv-tests build prerequisites**

```bash
sudo apt-get install -y autoconf automake autotools-dev device-tree-compiler
```

**3. Clone riscv-tests**

```bash
git clone --recursive https://github.com/riscv-software-src/riscv-tests
```

`--recursive` matters: `encoding.h` comes from the `riscv-test-env` submodule, and step 5 expects it at `<clone>/env/`.

The two halves of this repo's `Benchmarks/` folder come from this clone in **different** ways, which is the one thing to get right:

| | built by | why |
|---|---|---|
| `rv32ui-p/` ISA tests | riscv-tests' own build (step 4) | stock output, used unmodified |
| `rv32ui-p-benchmarks/` | this repo's `port/Makefile` (step 5) | riscv-tests' build produces the UART-dependent binaries described above |

**4. Build and copy the ISA tests**

```bash
cd riscv-tests
autoconf
./configure --prefix=/opt/riscv/target
make
```

Copy the resulting `rv32ui-p-*` ELF binaries into `Benchmarks/rv32ui-p/`, together with a disassembly listing for each:

```bash
riscv64-unknown-elf-objdump -D rv32ui-p-add > rv32ui-p-add.dump
```

Rebuilding from a clean clone should produce binaries functionally identical to the ones checked in (same test names, same instruction sequences).

This `make` also builds `benchmarks/`, producing `dhrystone.riscv`, `qsort.riscv` and so on. **Those are the stock UART-dependent builds and are not what this repo ships** — ignore them and use step 5 instead.

**5. Build the eight benchmarks against the `port/` runtime**

```bash
cd Benchmarks/rv32ui-p-benchmarks/port
make RVT=/path/to/your/riscv-tests/benchmarks
```

`RVT` points at the `benchmarks/` directory of the clone from step 3. The `Makefile` takes the benchmark sources and `common/util.h` from there and links them against `crt0.S` + `bm_runtime.c` + `link.ld` instead of riscv-tests' `crt.S` + `syscalls.c`. If `RVT` is wrong or missing, the build stops with a message telling you what to pass rather than a missing-header error.

Each benchmark produces:

| file | purpose | shipped here |
|---|---|---|
| `<name>.riscv` | ELF — the input for Vitis HLS C-simulation and cosim | yes |
| `<name>.bin` | flat image — loaded to `0x80000000` over JTAG on hardware | yes |
| `<name>.dump` | `objdump` disassembly | yes |
| `<name>_syms.tcl` | addresses of the result globals, read back after a run | yes |
| `<name>.mem` | one hex word per line, for RTL testbench preload | no |

The `_syms.tcl` addresses **differ per benchmark** — each build places those globals after a different amount of `.data` — so they are generated per binary rather than shared. Reading `bm_instret` at another benchmark's address returns whatever happens to live there.

The toolchain, flags and sources are all fixed by the `Makefile`, so a rebuild from the same riscv-tests commit reproduces the checked-in binaries.

`spmv` is not included: it does not currently run on these cores.

## Running in Vitis HLS (UI Workflow)

**1. Open the Project**

Launch Vitis HLS / the Vitis Unified IDE and open the component folder you want to work with (`Algorithmic_Style_Core/` or `Pipelined_Cycle_Optimized/`) as a component.

**2. Verify Source Files**

In **Sources**, confirm the component's `src/*.cpp` is added. In **Test Bench**, confirm the **matching** testbench is added — and this matters more than it looks:

| Core source | Testbench | Data memory in the signature |
|---|---|---|
| `Pipelined_Cycle_Optimized/src/pipelined_core.cpp` | `Testbench_elf_lanes.cpp` | four `volatile uint8_t*` lanes |
| `Pipelined_Cycle_Optimized/src/pipelined_core_ii2_wordport.cpp` | `Testbench_elf_wordport.cpp` | one `volatile uint32_t*` |
| `Pipelined_Area_Optimized/src/core.cpp` | `Testbench_elf_strobe.cpp` | one `dmem_strobe_word_t*` |
| `Algorithmic_Style_Core/src/algorithmic_core.cpp` | `Testbench_elf.cpp` | one `volatile uint32_t*` |

Each configuration presents a different top-level port list, so the testbenches
are **not interchangeable**. Pair them wrongly and the link fails with an
undefined `riscv_step` and C simulation never starts. Each component's
`hls_config.cfg` already names the right one.

The area-optimized component is a **single translation unit**: every header in
its `src/` is a *section* of `core.cpp`, included once, in order, and they are
not independent modules. Splitting them into separate translation units would
break the single definition of the architectural state and stop Vitis inlining
the stages into the loop body, which is what the `II = 1` schedule depends on.
Its testbench therefore compiles with `-I ./src` as well as `-I ./include`,
because it needs `core_types.h` for the strobe word type.

**3. C Simulation Settings**

Each testbench takes the benchmark ELF as `argv[1]` and falls back to a bare
filename if no argument is given. From the command line that argument is
`csim.argv`:

```bash
cd Pipelined_Cycle_Optimized
cp hls_config.cfg run.cfg
echo "csim.argv=/abs/path/to/Benchmarks/rv32ui-p-benchmarks/vvadd.riscv" >> run.cfg
vitis-run --mode hls --csim --config ./run.cfg --work_dir ./w
```

`hls_config.cfg` is written with a trailing newline so that appending a setting
like this works. Without one the appended text joins the last line and is
silently ignored — and if the line it joins is `syn.file`, the core is never
compiled and every symbol in it comes back undefined.

**C/RTL cosimulation runs in a different working directory than C-simulation**, so a relative path that resolves during C-sim can fail during cosim. Pass an **absolute path** as the C-sim program argument so both steps behave the same:

```
I:/path/to/this-repo/Benchmarks/rv32ui-p-benchmarks/qsort.riscv
```

The fallback filename compiled into the testbench is only a convenience for a quick C-sim run from the component directory; it is not expected to resolve under cosim.

Confirm `CFLAGS`/`CSIMFLAGS` (and the C testbench's `CFLAGS`) include `-I ./include`.

**4. Run C Simulation**

Flow Navigator → **C Simulation** → Run. A correct run prints a `SUMMARY: X Passed, Y Failed` line from the testbench. All included benchmarks should pass.

**5. Run C Synthesis**

Flow Navigator → **C Synthesis** → Run. No argument changes are needed — the default clock period and target part are correct as configured. This generates the VHDL/Verilog RTL under the component's `hls/syn` output directory (one subfolder each for VHDL, Verilog, and logs).

**6. Run C/RTL Cosimulation**

Flow Navigator → **C/RTL COSIMULATION** → Run. This can take several minutes and use significant disk space (potentially tens of GB) depending on how many benchmark cases run in a single testbench invocation — batching multiple benchmarks into one testbench call is significantly faster and more space-efficient than running cosim once per benchmark. A pass/fail result at the end indicates whether cosim matched the C-sim reference data.

## Results

See [`RESULTS.md`](RESULTS.md). The short version, from **hardware** on the
KCU116 (42 runs across two lab sessions, all as expected):

| | cycle-opt. | **area-opt.** | Ibex |
|---|---:|---:|---:|
| LUT | 5,702 | **1,980** | 1,940 |
| FF | 3,004 | 1,595 | **702** |
| F<sub>max</sub> | 226 MHz | 250 MHz | 242 MHz |
| suite cycles @ 100 MHz | **842,339** | 924,428 | 1,086,465 |
| suite time @ own F<sub>max</sub> | 3.727 ms | **3.698 ms** | 4.490 ms |
| CoreMark/MHz | **0.971** | 0.911 | 0.915 |
| dhrystone CPI | **1.274** | 1.432 | 1.43–1.75 |

The cycle-optimized core uses **22.5% fewer cycles** than Ibex at a shared clock
and finishes the suite **17.0% faster**, at about 2.9× the LUTs. The
area-optimized core is **18% faster than Ibex on the suite at essentially the
same area** (1,980 LUT against 1,940) — but with 2.3× the flip-flops, and at
parity rather than ahead on CoreMark per cycle. `RESULTS.md` states both sides.
