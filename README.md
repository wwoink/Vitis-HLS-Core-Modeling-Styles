# Vitis_Core_Repo

RISC-V core implementations (algorithmic and pipelined) built for Xilinx Vitis HLS, along with the RISC-V benchmark suite used to validate them.

## Repository Layout

- `Algorithmic_Style_Core/` — non-pipelined, behavioral RV32I core (see paper Section IV).
- `Pipelined_Style_Core/` — explicit-state, structurally pipelined RV32I core (see paper Section V).
- `Benchmarks/` — compiled RISC-V test/benchmark binaries used as C-sim and Co-sim inputs for both cores.

## Benchmarks

The `Benchmarks/` folder contains the compiled `.riscv` ELF binaries (plus `objdump` `.dump` listings) used to exercise both cores in C-simulation. These are **not hand-written** — they are built directly from the official [riscv-software-src/riscv-tests](https://github.com/riscv-software-src/riscv-tests) repository. Nothing in this folder should be taken on faith; anyone can rebuild the exact same binaries from source using the steps below.

- `Benchmarks/rv32ui-p/` — the RV32UI ISA compliance tests (`rv32ui-p-add`, `rv32ui-p-lw`, `rv32ui-p-beq`, etc.), built from `riscv-tests/isa/`.
- `Benchmarks/rv32ui-p-benchmarks/` — the RV32UI benchmark suite (`dhrystone`, `median`, `memcpy`, `multiply`, `qsort`, `rsort`, `spmv`, etc.), built from `riscv-tests/benchmarks/`.
- `Benchmarks/rv32ui-p/unsupported Tests/` — tests that are not currently supported by this core (e.g. `rv32ui-p-fence_i`, which requires an instruction-cache-invalidation mechanism this design does not implement). Kept separate so it's clear these are excluded intentionally, not missing by accident.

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

**3. Build riscv-tests**

```bash
git clone --recursive https://github.com/riscv-software-src/riscv-tests
cd riscv-tests
autoconf
./configure --prefix=/opt/riscv/target
make
make install
```

This builds both `isa/` (producing the `rv32ui-p-*` ISA tests) and `benchmarks/` (producing `dhrystone.riscv`, `median.riscv`, `qsort.riscv`, etc.) as RV32 ELF binaries.

**4. Generate the `.dump` listings**

The `.dump` files in this repo are plain `objdump` disassembly listings, generated per binary:

```bash
riscv64-unknown-elf-objdump -D rv32ui-p-add > rv32ui-p-add.dump
```

(or looped over every built binary in `isa/` and `benchmarks/`).

**5. Copy the results**

Copy the resulting ELF binaries and `.dump` files into `Benchmarks/rv32ui-p/` and `Benchmarks/rv32ui-p-benchmarks/` respectively, matching the layout already in this repo.

Rebuilding from a clean clone of `riscv-tests` should produce binaries that are functionally identical to the ones checked into this repo (same test names, same instruction sequences).

## Running in Vitis HLS (UI Workflow)

**1. Open the Project**

Launch Vitis HLS / the Vitis Unified IDE and open the component folder you want to work with (`Algorithmic_Style_Core/` or `Pipelined_Style_Core/`) as a component.

**2. Verify Source Files**

In **Sources**, confirm the component's `src/*.cpp` is added. In **Test Bench**, confirm the correct testbench is added — some components have multiple testbench variants (e.g. a batch ELF runner vs. a single hardcoded test); Currently each core should only have 1 testbench. This is for simplicity at the moment.

**3. C Simulation Settings**

Note that C/RTL cosimulation runs in a different working directory than C-sim, so a testbench relying on a hardcoded relative path can break between the two steps. `Algorithmic_Style_Core`'s testbench avoids this by resolving the benchmark directory at runtime instead of hardcoding a relative path depth (see `Testbench_Final.cpp`'s `resolve_benchmark_path`).

Confirm `CFLAGS`/`CSIMFLAGS` (and the C testbench's `CFLAGS`) include `-I ./include`.

**4. Run C Simulation**

Flow Navigator → **C Simulation** → Run. A correct run prints a `SUMMARY: X Passed, Y Failed` line from the testbench. All included benchmarks should pass.

**5. Run C Synthesis**

Flow Navigator → **C Synthesis** → Run. No argument changes are needed — the default clock period and target part are correct as configured. This generates the VHDL/Verilog RTL under the component's `hls/syn` output directory (one subfolder each for VHDL, Verilog, and logs).

**6. Run C/RTL Cosimulation**

Flow Navigator → **C/RTL COSIMULATION** → Run. This can take several minutes and use significant disk space (potentially tens of GB) depending on how many benchmark cases run in a single testbench invocation — batching multiple benchmarks into one testbench call is significantly faster and more space-efficient than running cosim once per benchmark. A pass/fail result at the end indicates whether cosim matched the C-sim reference data.

## Results

### `Pipelined_Style_Core/src/core.cpp` — AXI/DRAM memory back end (instruction line buffer + write-back data cache)

| Benchmark | Start Clock | End Clock | Total Cycles | # Instructions | Stall  | RTL CPI     | CLK       |
|-----------|-------------|-----------|---------------|-----------------|--------|-------------|-----------|
| QSORT     | 39          | 5013509   | 5013470       | 233942          | 102013 | 21.43039728 | 273.97MHz |
| TOWERS    | 39          | 290145    | 290106        | 11938           | 2676   | 24.30105545 | 273.97MHz |
| MEMCPY    | 39          | 746602    | 746563        | 37074           | 4629   | 20.13710417 | 273.97MHz |
| MULTIPLY  | 39          | 926685    | 926646        | 60594           | 8584   | 15.29270225 | 273.97MHz |
| RSORT     | 39          | 8441249   | 8441210       | 372918          | 21706  | 22.635566   | 273.97MHz |
| DHRYSTONE | 39          | 5167805   | 5167766       | 231368          | 45786  | 22.33569897 | 273.97MHz |
| VVADD     | 39          | 256473    | 256434        | 11072           | 2048   | 23.16058526 | 273.97MHz |
| MEDIAN    | 39          | 359330    | 359291        | 15427           | 4095   | 23.28975173 | 273.97MHz |

### `Pipelined_Style_Core/src/onchip_core.cpp` — on-chip memory only

| Benchmark | Start Clock | End Clock | Total Cycles | # Instructions | Stall  | RTL CPI     | CLK       |
|-----------|-------------|-----------|---------------|-----------------|--------|-------------|-----------|
| QSORT     | 39          | 1679854   | 1679815       | 233942          | 102013 | 7.180476357 | 303.34MHz |
| TOWERS    | 39          | 73149     | 73110         | 11938           | 2676   | 6.124141397 | 303.34MHz |
| MEMCPY    | 39          | 208594    | 208555        | 37074           | 4629   | 5.62537088  | 303.34MHz |
| MULTIPLY  | 39          | 345969    | 345930        | 60594           | 8584   | 5.708981087 | 303.34MHz |
| RSORT     | 39          | 1973199   | 1973160       | 372918          | 21706  | 5.291136907 | 303.34MHz |
| DHRYSTONE | 39          | 1385849   | 1385810       | 231368          | 45786  | 5.989635559 | 303.34MHz |
| VVADD     | 39          | 65679     | 65640         | 11072           | 2048   | 5.928468208 | 303.34MHz |
| MEDIAN    | 39          | 97509     | 97470         | 15427           | 4095   | 6.318143515 | 303.34MHz |

Both tables are the same pipelined design (`Pipelined_Style_Core`), differing only in memory back end: `core.cpp` targets external AXI/DRAM with a cache, `onchip_core.cpp` targets fixed-latency on-chip block RAM. This matches the two interchangeable memory back ends described in the paper (Section V-C).

### `Algorithmic_Style_Core/src/core.cpp` — non-pipelined implementation, inline off

| Benchmark | Start Clock | End Clock | Total Cycles | # Instructions | RTL CPI     | CLK       |
|-----------|-------------|-----------|---------------|-----------------|-------------|-----------|
| QSORT     | 39          | 13081012  | 13080973      | 233751          | 55.96114241 | 211.79MHz |
| TOWERS    | 39          | 693033    | 692994        | 11943           | 58.02511932 | 211.79MHz |
| MEMCPY    | 39          | 2097499   | 2097460       | 37094           | 56.54445463 | 211.79MHz |
| MULTIPLY  | 39          | 3338221   | 3338182       | 60550           | 55.13099917 | 211.79MHz |
| RSORT     | 39          | 21210939  | 21210900      | 372955          | 56.87254495 | 211.79MHz |
| DHRYSTONE | 39          | 13133861  | 13133822      | 231394          | 56.75956161 | 211.79MHz |
| VVADD     | 39          | 618602    | 618563        | 11018           | 56.14113269 | 211.79MHz |
| MEDIAN    | 39          | 861001    | 860962        | 15382           | 55.97204525 | 211.79MHz |

These numbers confirm what Section IV-B of the paper predicts: with no explicit pipeline structure in the source, the scheduler falls back to the conservative case on nearly every register-file access, landing around 55–58 cycles per instruction versus the pipelined core's ~5–24 (see tables above, depending on memory back end).

### `Algorithmic_Style_Core/src/core.cpp` — non-pipelined implementation, inline on

**TODO:** not yet measured.