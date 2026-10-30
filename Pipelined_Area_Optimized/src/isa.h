#ifndef CORE_V2_ISA_H
#define CORE_V2_ISA_H

// ============================================================================
// RV32 encoding constants
// ============================================================================
// Section of core.cpp (single translation unit) -- see core.cpp.
//
// The golden core used bare hex literals with a trailing comment. These are the
// same values, named once. Only major opcodes and mcause codes are named;
// funct3/funct7 values and CSR addresses stay as literals-with-comments at the
// point of use, exactly as in golden, to keep the transcription surface small.
//
// Cross-check table (golden literal -> name):
//   0x03 LOAD   0x0F MISC_MEM  0x13 OP_IMM  0x17 AUIPC  0x23 STORE  0x2F AMO
//   0x33 OP     0x37 LUI       0x63 BRANCH  0x67 JALR   0x6F JAL    0x73 SYSTEM

namespace opc {
    constexpr unsigned LOAD     = 0x03;
    constexpr unsigned MISC_MEM = 0x0F; // FENCE, FENCE.I
    constexpr unsigned OP_IMM   = 0x13;
    constexpr unsigned AUIPC    = 0x17;
    constexpr unsigned STORE    = 0x23;
    constexpr unsigned AMO      = 0x2F;
    constexpr unsigned OP       = 0x33; // R-type
    constexpr unsigned LUI      = 0x37;
    constexpr unsigned BRANCH   = 0x63;
    constexpr unsigned JALR     = 0x67;
    constexpr unsigned JAL      = 0x6F;
    constexpr unsigned SYSTEM   = 0x73;
}

// mcause exception codes used by the core (golden literals: 2, 3, 4, 6, 11).
namespace mcause {
    constexpr unsigned ILLEGAL_INSTR    = 2;
    constexpr unsigned BREAKPOINT       = 3;
    constexpr unsigned LOAD_MISALIGNED  = 4;
    constexpr unsigned STORE_MISALIGNED = 6; // Store/AMO address misaligned
    constexpr unsigned ECALL_M          = 11;
}

#endif // CORE_V2_ISA_H
