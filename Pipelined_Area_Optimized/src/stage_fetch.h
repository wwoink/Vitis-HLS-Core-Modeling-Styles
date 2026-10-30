#ifndef CORE_V2_STAGE_FETCH_H
#define CORE_V2_STAGE_FETCH_H

#include <ap_int.h>
#include <cstdint>
#include <iostream>
#include "core_types.h"
#include "core_state.h"
#include "memmap.h"

// ============================================================================
// Stage: Fetch
// ============================================================================
// Section of core.cpp (single translation unit) -- see core.cpp.
// Moved verbatim from golden lines 315-344.

FetchOut fetch(volatile uint32_t* imem, ap_uint<32> fetch_pc) {
    // Inlined with the other stages. As separate RTL modules these stages had
    // registered boundaries whose depth propagated into the loop; dissolving
    // all four together takes II from 3 to 2. No stage does it alone.
    #pragma HLS INLINE
    FetchOut f;

    unsigned im_idx = addr_to_idx((unsigned)fetch_pc);

    #ifdef __SYNTHESIS__
        f.instr = (ap_uint<32>)imem[im_idx];
    #else
        if (im_idx < RAM_SIZE) {
            f.instr = (ap_uint<32>)imem[im_idx];
        } else {
            f.instr = 0;
        }
    #endif
    f.pc = fetch_pc;

    if(CORE_DEBUG) {
        std::cout << "\n------------------------------------------------------------\n";
        std::cout << "[FETCH] PC=0x" << std::hex << (unsigned)fetch_pc
                  << " Instr=0x" << (unsigned)f.instr << std::dec << "\n";
    }
    return f;
}

#endif // CORE_V2_STAGE_FETCH_H
