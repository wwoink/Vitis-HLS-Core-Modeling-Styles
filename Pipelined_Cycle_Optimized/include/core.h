#ifndef CORE_H
#define CORE_H

#include <ap_int.h>
#include <iostream>

// =======================================================
// Global memory configuration
// =======================================================
#define RAM_SIZE 65536   // 64K words = 256 KB per port, sized to fit on-chip BRAM
// RISC-V Default Memory Map
#define DRAM_BASE 0x80000000
// Top of the on-chip region, derived from RAM_SIZE so it cannot drift if the
// memory is resized. Matches Algorithmic_Core/include/core.h and the
// _stack_top in both linker scripts (0x8003FFF0 at 256 KB). crt0 sets sp from
// the linker script anyway; this is the reset value the core starts with.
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