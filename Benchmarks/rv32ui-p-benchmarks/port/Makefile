# Makefile -- rebuild the riscv-tests benchmarks for the two cores under test.
#
#   make            # build all 8 benchmarks
#   make vvadd      # just one
#   make clean
#
# Produces, per benchmark:
#   <name>.riscv       ELF, for HLS C-simulation
#   <name>.bin         raw image, loaded to 0x80000000 over JTAG
#   <name>.mem         XPM hex image, for the RTL testbenches
#   <name>.dump        disassembly
#
# Why these are rebuilt rather than using the prebuilt binaries in the parent
# directory: those print through a 16550 UART at 0x10000000 and poll it for
# transmitter-ready before every character. Neither core has that UART, and the
# HLS core cannot even address it -- its dmem port is a 16-bit word index, so
# 0x10000000 truncates to dmem word 0. They hang. See port/crt0.S.
#
# Output is dropped entirely; each benchmark's main() returns verify()'s result
# and that becomes the exit code in tohost, which is the pass/fail signal.

CROSS   ?= riscv64-unknown-elf-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
OBJDUMP := $(CROSS)objdump
NM      := $(CROSS)nm

# _zicsr for the mcycle/minstret reads in setStats() and the csrr/csrw in the
# trap handler. No instruction either core lacks.
MARCH ?= rv32i_zicsr
MABI  ?= ilp32
OPT   ?= -O2

# Point RVT at the benchmarks/ directory of an upstream
# riscv-software-src/riscv-tests clone. The default is a copy vendored beside
# this checkout; override it on the command line:
#   make RVT=/path/to/riscv-tests/benchmarks
#
# Do NOT use the riscv-tests copy bundled inside the lowRISC Ibex tree -- that
# is an older subset and omits memcpy, among others.
RVT  ?= ../../riscv-tests/benchmarks

# encoding.h comes from riscv-tests' riscv-test-env submodule, which sits beside
# benchmarks/ in a --recursive clone. Override if yours is elsewhere.
ENV  ?= $(RVT)/../env
PORT := .

BENCHMARKS := vvadd median qsort towers rsort multiply dhrystone memcpy

vvadd_SRCS     := $(RVT)/vvadd/vvadd_main.c
median_SRCS    := $(RVT)/median/median.c $(RVT)/median/median_main.c
qsort_SRCS     := $(RVT)/qsort/qsort_main.c
towers_SRCS    := $(RVT)/towers/towers_main.c
rsort_SRCS     := $(RVT)/rsort/rsort.c
multiply_SRCS  := $(RVT)/multiply/multiply.c $(RVT)/multiply/multiply_main.c
dhrystone_SRCS := $(RVT)/dhrystone/dhrystone.c $(RVT)/dhrystone/dhrystone_main.c
memcpy_SRCS    := $(RVT)/memcpy/memcpy_main.c

CFLAGS := -march=$(MARCH) -mabi=$(MABI) -mcmodel=medany \
	$(OPT) -g -ffreestanding -fno-builtin -fno-common -Wno-implicit \
	-I$(RVT)/common -I$(ENV) -I$(PORT) \
	-DPREALLOCATE=0 -DHOST_DEBUG=0

# dhrystone needs its own directory on the include path and the standard
# riscv-tests iteration count.
dhrystone_CFLAGS := -I$(RVT)/dhrystone -DDHRY_ITERS=2000

LDFLAGS := -nostdlib -nostartfiles -T $(PORT)/link.ld
LDLIBS  := -lgcc

TARGETS := $(addsuffix .riscv, $(BENCHMARKS))
BINS    := $(addsuffix .bin,   $(BENCHMARKS))
MEMS    := $(addsuffix .mem,   $(BENCHMARKS))
DUMPS   := $(addsuffix .dump,  $(BENCHMARKS))

SYMS    := $(addsuffix _syms.tcl, $(BENCHMARKS))

# 'all' is defined below check-rvt, so name it explicitly -- otherwise a bare
# 'make' would run only the guard and exit 0 having built nothing.
.DEFAULT_GOAL := all

# Fail with something readable rather than a missing-header error if RVT was
# not supplied and no riscv-tests sits beside this checkout.
check-rvt:
	@test -f "$(RVT)/vvadd/vvadd_main.c" || { \
	  echo "";                                                                  \
	  echo "ERROR: riscv-tests benchmark sources not found at:"; \
	  echo "         $(RVT)";                                                   \
	  echo "";                                                                  \
	  echo "  Clone riscv-tests and point RVT at its benchmarks/ directory:";   \
	  echo "    git clone --recursive https://github.com/riscv-software-src/riscv-tests"; \
	  echo "    make RVT=/path/to/riscv-tests/benchmarks";                      \
	  echo "";                                                                  \
	  echo "  --recursive matters: encoding.h comes from the riscv-test-env";   \
	  echo "  submodule, which the build expects at \$$(RVT)/../env.";          \
	  echo "";                                                                  \
	  exit 1; }

all: check-rvt $(TARGETS) $(BINS) $(MEMS) $(DUMPS) $(SYMS)

.SECONDEXPANSION:
%.riscv: $$(%_SRCS) $(PORT)/bm_runtime.c $(PORT)/crt0.S $(PORT)/link.ld
	$(CC) $(CFLAGS) $($*_CFLAGS) $($*_SRCS) $(PORT)/bm_runtime.c $(PORT)/crt0.S \
		$(LDFLAGS) -Wl,-Map,$*.map $(LDLIBS) -o $@

%.bin: %.riscv
	$(OBJCOPY) -O binary $< $@

%.dump: %.riscv
	$(OBJDUMP) -D -S $< > $@

# One 32-bit word per line, word 0 at 0x80000000 -- what xpm_memory's
# MEMORY_INIT_FILE and the RTL testbenches expect.
%.mem: %.bin
	od -An -tx4 -v -w4 $< | tr -d ' ' > $@

# Symbol addresses the run scripts read back. These are NOT the same across
# builds -- each benchmark has a different amount of .data ahead of them -- so
# every benchmark gets its own file and the run script sources the matching one.
%_syms.tcl: %.riscv
	@echo "# Auto-generated by 'make' -- result symbol addresses for $*." > $@
	@echo "set BM_CYCLES_ADDR 0x`$(NM) $< | awk '/ bm_cycles$$/{print $$1}'`" >> $@
	@echo "set BM_INSTRET_ADDR 0x`$(NM) $< | awk '/ bm_instret$$/{print $$1}'`" >> $@
	@echo "set BM_INSTRET_TOTAL_ADDR 0x`$(NM) $< | awk '/ bm_instret_total$$/{print $$1}'`" >> $@
	@echo "set TRAP_MCAUSE_ADDR 0x`$(NM) $< | awk '/ trap_mcause$$/{print $$1}'`" >> $@
	@echo "set TRAP_MEPC_ADDR 0x`$(NM) $< | awk '/ trap_mepc$$/{print $$1}'`" >> $@

$(BENCHMARKS): %: %.riscv %.bin %.mem %.dump

clean:
	rm -f *.riscv *.bin *.mem *.dump *.map *_syms.tcl

.PHONY: all clean check-rvt $(BENCHMARKS)
