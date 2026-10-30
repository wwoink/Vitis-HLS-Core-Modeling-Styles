#ifndef CORE_V2_CORE_STATE_H
#define CORE_V2_CORE_STATE_H

#include <ap_int.h>
#include "core.h"   // RAM_SIZE, DRAM_BASE, DMEM_STACK_TOP; extern ENTRY_PC/DTB_ADDR/CORE_DEBUG

// ============================================================================
// Global architectural state
// ============================================================================
// Section of core.cpp (single translation unit) -- see core.cpp.
//
// This header DEFINES globals. It must be included from exactly one
// translation unit (core.cpp). The testbench links against ENTRY_PC, DTB_ADDR
// and CORE_DEBUG through the extern declarations in ii1/include/core.h.
//
// BRIEF constraint 5: architectural state is global and stays global. It is
// declared outside the instruction loop so it persists across iterations;
// this is the whole method the paper describes. Do not move it into the loop
// body or into a class with a per-iteration constructor.
//
// Moved verbatim from golden lines 7-14 (debug switch) and 114-164 (state).

// ------------------------------------------------------------
// Global Debug Switch
// ------------------------------------------------------------
// core.h (included above) declares `extern bool CORE_DEBUG;`. Under synthesis
// the identifier is then redefined as a constant so every `if (CORE_DEBUG)`
// print folds away. The include order matters: the extern declaration must
// precede the #define.
#ifdef __SYNTHESIS__
#define CORE_DEBUG false
#else
bool CORE_DEBUG = true;
#endif // This must be toggled in the testbench

// ------------------------------------------------------------
// Global Architectural State
// ------------------------------------------------------------
#ifdef __SYNTHESIS__
    ap_uint<32> pc = 0x80000000;
#else
    ap_uint<32> pc = 0;
#endif
ap_int<32>  regfile[32];
#if CFG_REGFILE_RAM
// Second read port. A RAM gives one read per cycle; decode needs two, so the
// file is mirrored and both copies are written together in writeback. Two
// 32x32 LUT-RAMs cost far less than 1,024 flip-flops.
ap_int<32>  regfile2[32];
#endif
bool is_finished = false;

// --- Load Reserved / Store Conditional State ---
ap_uint<32> lr_addr = 0;
bool lr_valid = false;

// --- Deferred HTIF acknowledge ---
// A store to <tohost> used to write <fromhost> in the same memory-stage
// invocation. Those two stores are not mutually exclusive, so they cannot share
// the single dmem port and the acknowledge claimed a state of its own, holding
// run_memory_stage at 3 states (and, because II == D for this loop, holding the
// whole loop at II=5). Recording the request here and servicing it on a later
// invocation that performs no data access makes the two stores exclusive, so
// they can share one port slot. The guest polls <fromhost> in a loop, so an
// acknowledge that lands a cycle or two later is not observable.
bool htif_ack_pending = false;

// --- CSRs ---
ap_uint<32> csr_mtvec = 0;
ap_uint<32> csr_mepc = 0;
ap_uint<32> csr_mcause = 0;
ap_uint<32> csr_mscratch = 0;

// CFG_AREA_CUT_NARROW_COUNTERS: the top-level interface only ever reads the
// low 32 bits (cycles_output/instret_output cast to (ap_uint<32>) in
// core.cpp) and max_cycles is a 32-bit int, so the high word can never be
// observed within any run this core will be asked to do. Default keeps
// golden's 64-bit counters. core.cpp (out of this agent's territory) writes
// these with plain `= 0` and `++`, both width-agnostic, so it needs no edit
// either way.
#if CFG_AREA_CUT_NARROW_COUNTERS
ap_uint<32> csr_mcycle = 0;   // Cycle Counter (0xB00; 0xB80 reads 0, see csr.h)
ap_uint<32> csr_minstret = 0; // Instructions Retired (0xB02; 0xB82 reads 0)
#else
ap_uint<64> csr_mcycle = 0;   // Cycle Counter (0xB00/0xB80)
ap_uint<64> csr_minstret = 0; // Instructions Retired (0xB02/0xB82)
#endif
ap_uint<32> csr_mstatus = 0;  // Status Register (0x300)

// --- Interrupts & Timer ---
ap_uint<32> csr_mie = 0; // Interrupt Enable Register (0x304)
ap_uint<32> csr_mip = 0; // Interrupt Pending Register (0x344)
ap_uint<64> mtimecmp = 0xFFFFFFFFFFFFFFFF;

// --- Sink CSRs (accept writes, minimal/no effect in M-mode-only core) ---
ap_uint<32> csr_mtval = 0;         // Trap Value (0x343)
ap_uint<32> csr_medeleg = 0;       // Exception Delegation (0x302) - no S-mode, sink
ap_uint<32> csr_mideleg = 0;       // Interrupt Delegation (0x303) - no S-mode, sink
ap_uint<32> csr_mcountinhibit = 0; // Counter Inhibit (0x320)
ap_uint<32> csr_satp = 0;          // S-mode Address Translation (0x180) - sink

// --- Global Variable Master Definitions ---
ap_uint<32> ENTRY_PC;
ap_uint<32> DTB_ADDR;

#endif // CORE_V2_CORE_STATE_H
