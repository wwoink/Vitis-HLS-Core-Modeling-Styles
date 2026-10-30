#ifndef CORE_V2_MEMMAP_H
#define CORE_V2_MEMMAP_H

#include "config.h"
#include "core.h"   // DRAM_BASE, RAM_SIZE

// ============================================================================
// Address map and address translation
// ============================================================================
// Section of core.cpp (single translation unit) -- see core.cpp.
// addr_to_idx moved verbatim from golden lines 85-112 (ZERO_BASE_TEST renamed
// CFG_ZERO_BASE_ADDRESSING). The address constants below are the literals the
// golden memory stage used inline, named once.

// ------------------------------------------------------------
// Memory-mapped addresses (byte addresses as seen by the program)
// ------------------------------------------------------------
namespace mmio {
    // UART window: any address with the top 20 bits equal to 0x10000.
    constexpr unsigned UART_MASK  = 0xFFFFF000;
    constexpr unsigned UART_MATCH = 0x10000000;

    // CLINT
    constexpr unsigned MTIMECMP_LO = 0x02004000;
    constexpr unsigned MTIMECMP_HI = 0x02004004;
    constexpr unsigned MTIME_LO    = 0x0200BFF8;
    constexpr unsigned MTIME_HI    = 0x0200BFFC;

    // HTIF
    constexpr unsigned TOHOST   = 0x80001000;
    constexpr unsigned FROMHOST = 0x80001040;
}

// ------------------------------------------------------------
// Address Translation Helper
// ------------------------------------------------------------
// Synthesis: m_axi base=0, index = full_byte_addr / 4
//   Allows core to reach DDR (0x80000000) AND UART (0x10000000)
// Simulation: ram[] is flat 128MB array, index = offset within DDR
static unsigned addr_to_idx(unsigned byte_addr) {
    #pragma HLS INLINE
    #if CFG_ZERO_BASE_ADDRESSING
        // Zero-base bring-up mode:
        //   0x00000000 -> index 0
        //   0x80000000 -> index 0
        //
        // This lets directed zero-base tests and ELF-generated
        // absolute DRAM addresses both work in the same test mode.
        if (byte_addr >= DRAM_BASE) {
            return (byte_addr - DRAM_BASE) >> 2;
        } else {
            return byte_addr >> 2;
        }
    #else
        #ifdef __SYNTHESIS__
            return byte_addr >> 2;
        #else
            return ((byte_addr & 0x07FFFFFF) - (DRAM_BASE & 0x07FFFFFF)) >> 2;
        #endif
    #endif
}

#endif // CORE_V2_MEMMAP_H
