#ifndef CORE_V2_CSR_H
#define CORE_V2_CSR_H

#include <ap_int.h>
#include "config.h"
#include "core_state.h"

// ============================================================================
// CSR read/write
// ============================================================================
// Section of core.cpp (single translation unit) -- see core.cpp.
// Moved from golden lines 250-313. The only edit is that the counter cases
// are wrapped in CFG_ENABLE_COUNTERS; with the default (1) the switch is
// identical to golden.
//
// Both functions are referenced only from the CSR instruction path
// (stage_execute.h exec_csr), so with CFG_ENABLE_ZICSR == 0 they are dead and
// the registers only they touch are pruned.

ap_uint<32> csr_read(unsigned addr) {
    #pragma HLS INLINE
    switch (addr) {
        // Machine Information
        case 0xF11: return 0;                                          // mvendorid
        case 0xF12: return 0;                                          // marchid
        case 0xF13: return 0;                                          // mimpid
        case 0xF14: return 0;                                          // mhartid
        // Machine ISA
        case 0x301: return 0x40001101;                                 // misa: RV32IMA
        // Machine Trap Setup
        case 0x300: return csr_mstatus;                                // mstatus
#if !CFG_AREA_CUT_SINK_CSRS
        case 0x302: return csr_medeleg;                                // medeleg
        case 0x303: return csr_mideleg;                                // mideleg
#endif
        case 0x304: return csr_mie;                                    // mie
        case 0x305: return csr_mtvec;                                  // mtvec
#if !CFG_AREA_CUT_SINK_CSRS
        case 0x320: return csr_mcountinhibit;                          // mcountinhibit
#endif
        // Machine Trap Handling
        case 0x340: return csr_mscratch;                               // mscratch
        case 0x341: return csr_mepc;                                   // mepc
        case 0x342: return csr_mcause;                                 // mcause
        case 0x343: return csr_mtval;                                  // mtval
        case 0x344: return csr_mip;                                    // mip
#if CFG_ENABLE_COUNTERS
        // Machine Counters
        case 0xB00: return (ap_uint<32>)csr_mcycle;                    // mcycle (low)
        case 0xB02: return (ap_uint<32>)csr_minstret;                  // minstret (low)
        // User Counter Aliases (read-only mirrors)
        case 0xC00: return (ap_uint<32>)csr_mcycle;                    // cycle
        case 0xC02: return (ap_uint<32>)csr_minstret;                  // instret
#if CFG_AREA_CUT_NARROW_COUNTERS
        // csr_mcycle/csr_minstret are 32 bits wide under this cut (see
        // core_state.h); the high word is architecturally always 0 (it would
        // require 2^32 cycles/instructions to become nonzero, which
        // max_cycles -- a 32-bit int -- never permits). Returned directly
        // instead of shifting a 32-bit value by 32.
        case 0xB80: return 0;                                          // mcycleh (high)
        case 0xB82: return 0;                                          // minstreth (high)
        case 0xC80: return 0;                                          // cycleh
        case 0xC82: return 0;                                          // instreth
#else
        case 0xB80: return (ap_uint<32>)(csr_mcycle >> 32);            // mcycleh (high)
        case 0xB82: return (ap_uint<32>)(csr_minstret >> 32);          // minstreth (high)
        case 0xC80: return (ap_uint<32>)(csr_mcycle >> 32);            // cycleh
        case 0xC82: return (ap_uint<32>)(csr_minstret >> 32);          // instreth
#endif
#endif
#if !CFG_AREA_CUT_SINK_CSRS
        // S-mode (sinks)
        case 0x180: return csr_satp;                                   // satp
#endif
        default:    return 0;
    }
}

void csr_write(unsigned addr, ap_uint<32> val) {
    #pragma HLS INLINE
    switch (addr) {
        // Machine Trap Setup
        case 0x300: csr_mstatus = val; break;        // mstatus
#if !CFG_AREA_CUT_SINK_CSRS
        case 0x302: csr_medeleg = val; break;         // medeleg (sink)
        case 0x303: csr_mideleg = val; break;         // mideleg (sink)
#endif
        case 0x304: csr_mie = val; break;             // mie
        case 0x305: csr_mtvec = val; break;           // mtvec
#if !CFG_AREA_CUT_SINK_CSRS
        case 0x320: csr_mcountinhibit = val; break;   // mcountinhibit (sink)
#endif
        // Machine Trap Handling
        case 0x340: csr_mscratch = val; break;        // mscratch
        case 0x341: csr_mepc = val; break;            // mepc
        case 0x342: csr_mcause = val; break;          // mcause
        case 0x343: csr_mtval = val; break;           // mtval
        case 0x344: csr_mip = val; break;             // mip
#if !CFG_AREA_CUT_SINK_CSRS
        // S-mode (sinks)
        case 0x180: csr_satp = val; break;            // satp (sink)
#endif
        // Read-only CSRs (misa, mhartid, counters) -- silently ignore writes.
        // With CFG_AREA_CUT_SINK_CSRS, medeleg/mideleg/mcountinhibit/satp
        // writes also fall through here and are silently ignored (WARL-zero
        // semantics), the same treatment every other unimplemented CSR
        // address already gets.
        default: break;
    }
}

#endif // CORE_V2_CSR_H
