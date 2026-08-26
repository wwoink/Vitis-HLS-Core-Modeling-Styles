#ifndef CORE_H
#define CORE_H

#include <ap_int.h>
#include <iostream>

// =======================================================
// Global memory configuration
// =======================================================
// On-chip BRAM experiment: the memory must actually FIT in on-chip BRAM, so
// RAM_SIZE is sized in words to a small window (not the old 128 MB, which could
// only ever be external DRAM). 1 MiB comfortably holds the rv32ui benchmarks
// plus stack. Bump this if a larger program overflows; it maps to BRAM/URAM.
#define RAM_SIZE (1u << 16)   // 65536 words = 256 KB -- matches the pipelined
                              // core and the Ibex SoC, so the three-way
                              // comparison uses the same memory. 1 MiB needed
                              // 512 BRAM36 for imem+dmem; xcku5p has 480.

// RISC-V Default Memory Map
#define DRAM_BASE 0x80000000
// Stack starts at the very top of the on-chip window and grows down toward the
// loaded image at the bottom. Kept in range so a folded index never goes OOB.
#define DMEM_STACK_TOP (DRAM_BASE + (RAM_SIZE << 2) - 16)

// =======================================================
// Global ELF / memory configuration variables
// =======================================================
extern ap_uint<32> ENTRY_PC;
extern ap_uint<32> DTB_ADDR;
extern bool CORE_DEBUG;

// =======================================================
// Core Interface
// =======================================================

// Initialization function
void riscv_init();

// Unified Memory Step Function
// [UPDATED] 'cycles_output' is now a pointer so the core can write back the final count.
void riscv_step(volatile uint32_t* ram, int max_cycles, int* cycles_output, ap_uint<32> entry_pc, ap_uint<32> dtb_addr, ap_uint<1> start);

#endif // CORE_H