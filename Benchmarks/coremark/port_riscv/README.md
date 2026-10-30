# CoreMark on the Pipelined HLS RISC-V softcore

A bare-metal `rv32i` port of [EEMBC CoreMark](../) for this core. Builds a
single image that runs both in Vitis HLS C-simulation and on the KCU116 over
JTAG.

## Why this port exists

The core's HTIF emulation (`core.cpp`) only *acknowledges* `tohost` writes — it
does not process `SYS_write`, so `printf` output never reaches a host console.
This port therefore:

- uses CoreMark's bundled `ee_printf` and **captures all output into an in-RAM
  buffer** (`coremark_console[]` in `htif.c`), which the testbench / JTAG script
  reads back after the run;
- reads the **`rdcycle` CSR** for timing;
- exits by writing an odd value to `tohost` at `0x80001000` (the core's stop
  condition), matching the other benchmarks;
- is fully freestanding (`-nostdlib`, only `libgcc` for soft mul/div/double),
  so no newlib is required.

The linker script reproduces the riscv-tests "p" layout the core is verified
against: `.text.init`@`0x80000000`, `.tohost`@`0x80001000`, `.text`@`0x80002000`.

## Prerequisites

A bare-metal RISC-V toolchain. On Ubuntu / WSL:

```bash
sudo apt install gcc-riscv64-unknown-elf
```

## Build

```bash
make                  # ITERATIONS=10 by default
make ITERATIONS=1     # fastest functional check for C-simulation
make ITERATIONS=2000  # a real run for the FPGA
make clean
```

Outputs:

| File | Use |
|------|-----|
| `coremark.riscv` | ELF — pass to `Testbench_coremark.cpp` in HLS C-sim |
| `coremark.bin` | raw image — load to DDR `0x80000000` over JTAG |
| `coremark.dump` | disassembly |
| `coremark_syms.tcl` | console-buffer addresses, sourced by `run_coremark.tcl` |

Options: `MARCH`/`MABI` (default `rv32i`/`ilp32`), `CORE_CLOCK_MHZ` (default 100,
affects only the reported Iterations/Sec, not CoreMark/MHz).

## Run in HLS C-simulation

CoreMark runs millions of instructions even at `ITERATIONS=1`, so C-sim is slow
— use it to confirm **correctness**, not for a score.

1. In Vitis HLS, set the test bench to `Testbench_coremark.cpp`.
2. Set the C-sim program argument to the ELF, e.g.
   `../../../../Benchmarks/coremark/port_riscv/coremark.riscv`.
3. Run C Simulation. The testbench prints the captured CoreMark report; look for
   **`Correct operation validated`**.

## Run on the FPGA (real score)

1. `make ITERATIONS=2000` (or higher).
2. Program the bitstream, then from XSCT:
   `xsct run_coremark.tcl`
3. Press `GPIO_SW_N` to start the core. The script prints the cycle count and
   the captured CoreMark report, including the `CoreMark 1.0 : ...` line.

For a *valid* CoreMark score the timed run must be ≥ 10 s of wall time; raise
`ITERATIONS` until that holds at your clock. The CoreMark/MHz figure is
independent of `CORE_CLOCK_MHZ`; absolute Iterations/Sec is not.

## Also runs on Ibex (unchanged binary)

The same image boots on the lowRISC Ibex reference core in `Ibex_KCU116/`, so
both cores can be scored on byte-identical code. Three things here make that
work:

- `crt0.S` has a **second entry point at `0x80000080`**, Ibex's reset vector
  (`boot_addr_i + 0x80`). Both entry points are a single `j _boot` into the same
  startup code, so neither core gets an instruction-count head start. The HLS
  core still enters at the ELF entry, `0x80000000`.
- `crt0.S` installs a **trap handler** in `mtvec` that records `mcause`/`mepc`
  (readable at the `trap_mcause` / `trap_mepc` symbols) and ends the run with
  exit code 255. Without it, a fault on Ibex would jump back to `0x80000000`
  and silently restart the benchmark instead of reporting anything.
- `MARCH` is `rv32i_zicsr`, because that handler uses explicit `csrr`/`csrw`.
  This adds no instruction either core lacks -- both implement `mtvec`,
  `mcause`, `mepc` and the cycle counter.

`make` additionally emits `coremark.mem`, an XPM hex image used by the Ibex
simulation testbench and for baking the program into BRAM at synthesis time.

Run it with `xsct ../../../Ibex_KCU116/sw/run_coremark_ibex.tcl`. See
`Ibex_KCU116/README.md` for what is and is not comparable between the two cores.

## ISA note (rv32i vs rv32im)

This builds `rv32i` with soft multiply/divide so it runs on the core with the
M-extension pruned at synthesis (`ENABLE_M_EXTENSION = false`). For a
hardware-multiply score, build `make MARCH=rv32im MABI=ilp32` **and** set
`ENABLE_M_EXTENSION = true` in `core.cpp` before re-synthesizing.
