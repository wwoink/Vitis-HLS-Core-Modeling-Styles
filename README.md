# Vitis_Core_Repo

RISC-V core implementations (algorithmic and pipelined) built for Xilinx Vitis HLS, along with the RISC-V benchmark suite used to validate them.

## Repository Layout

- `Algorithmic_Style_Core/` — non-pipelined, behavioral RV32I core (see paper Section IV).
- `Pipelined_Style_Core/` — explicit-state, structurally pipelined RV32I core (see paper Section V).
- `Pipelined_Style_Core/hw/` — the KCU116 FPGA flow: the block-design script, the
  `ap_memory`-to-BRAM glue, the cycle counter and the pin constraints. One script
  builds either core; they present the same top-level interface.
- `Benchmarks/` — RISC-V test and benchmark binaries, used as C-sim and cosim
  inputs and loaded onto the FPGA over JTAG.

Both cores use **256 KB of on-chip memory** (65536 words) with single-cycle
access and no caches, and are built for `xcku5p-ffvb676-2-e` at 100 MHz. Earlier
AXI/DRAM back ends have been removed; see [`RESULTS_ARCHIVE.md`](RESULTS_ARCHIVE.md)
for their measurements.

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

Launch Vitis HLS / the Vitis Unified IDE and open the component folder you want to work with (`Algorithmic_Style_Core/` or `Pipelined_Style_Core/`) as a component.

**2. Verify Source Files**

In **Sources**, confirm the component's `src/*.cpp` is added. In **Test Bench**, confirm the correct testbench is added — some components have multiple testbench variants (e.g. a batch ELF runner vs. a single hardcoded test); Currently each core should only have 1 testbench. This is for simplicity at the moment.

**3. C Simulation Settings**

Both components use `Testbench_elf.cpp`, which takes the benchmark ELF as `argv[1]` and falls back to a bare filename if no argument is given.

**C/RTL cosimulation runs in a different working directory than C-simulation**, so a relative path that resolves during C-sim can fail during cosim. Pass an **absolute path** as the C-sim program argument so both steps behave the same:

```
I:/path/to/Vitis_Core_Repo/Benchmarks/rv32ui-p-benchmarks/qsort.riscv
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

These figures are from **RTL simulation of the KCU116 SoC** — the generated
Verilog for each core, wired to the same 256 KB single-cycle on-chip memory and
measured by the same free-running cycle counter, gated from the first
instruction fetch to the HTIF `tohost` write. Both cores run byte-identical
binaries, so the only variable is the core.

Cycles and instructions are **whole-program** (startup, kernel and verification),
and divide directly to give CPI. Hardware measurement on the KCU116 is in
progress; these will be replaced with measured numbers when it completes.

### `Pipelined_Style_Core/src/pipelined_core.cpp` — structural pipeline, on-chip memory

| Benchmark | Total Cycles | # Instructions | RTL CPI |
|-----------|-------------:|---------------:|--------:|
| VVADD     |        8,885 |          3,971 |    2.24 |
| MEDIAN    |       15,539 |          6,303 |    2.47 |
| TOWERS    |        9,241 |          4,126 |    2.24 |
| MULTIPLY  |       55,301 |         21,463 |    2.58 |
| MEMCPY    |       64,309 |         29,622 |    2.17 |
| QSORT     |      361,255 |        134,820 |    2.68 |
| RSORT     |      409,013 |        190,640 |    2.15 |
| DHRYSTONE |      761,143 |        298,751 |    2.55 |

Synthesised initiation interval: **II = 2**. One loop iteration of this core is
one *modeled processor cycle*, so II is real FPGA clocks per modeled cycle and
the measured CPI (2.15–2.68) is II multiplied by the design's own cycles per
instruction.

### `Algorithmic_Style_Core/src/algorithmic_core.cpp` — behavioural, on-chip memory

| Benchmark | Total Cycles | # Instructions | RTL CPI |
|-----------|-------------:|---------------:|--------:|
| VVADD     |       27,787 |          3,970 |    7.00 |
| MEDIAN    |       44,111 |          6,302 |    7.00 |
| TOWERS    |       28,872 |          4,125 |    7.00 |
| MULTIPLY  |      150,231 |         21,462 |    7.00 |
| MEMCPY    |      207,344 |         29,621 |    7.00 |
| QSORT     |      943,730 |        134,819 |    7.00 |
| RSORT     |    1,334,470 |        190,639 |    7.00 |
| DHRYSTONE |    2,091,261 |        298,752 |    7.00 |

Synthesised initiation interval: **II = 7**. Here one loop iteration retires one
*instruction*, so II is cycles per instruction directly — which is why the
measured CPI is exactly 7.00 on every benchmark, with no variance. Nothing
stalls; the recurrence through the register file and memory sets the rate.

### Reading the two together

The structural core is **2.6x–3.3x faster** than the behavioural one on identical
binaries. That gap is the cost of letting the scheduler infer a pipeline from
straight-line behavioural code instead of declaring the pipeline registers,
forwarding paths and hazard logic explicitly — and it is the measurement the
behavioural core exists to provide.

Note the two II values are **not directly comparable**, because a loop iteration
means different things in each: a modeled cycle in the structural core, a retired
instruction in the behavioural one. The CPI column is the like-for-like figure.

Earlier results for the AXI/DRAM memory back ends, and for the pre-improvement
versions of both cores, are kept in [`RESULTS_ARCHIVE.md`](RESULTS_ARCHIVE.md).
Those sources are no longer in this repository.
