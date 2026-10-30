#ifndef CORE_V2_STAGE_DECODE_H
#define CORE_V2_STAGE_DECODE_H

#include <ap_int.h>
#include <iostream>
#include "isa.h"
#include "core_types.h"
#include "core_state.h"

// ============================================================================
// Stage: Decode (and immediate extraction)
// ============================================================================
// Section of core.cpp (single translation unit) -- see core.cpp.
// Immediate extractors moved verbatim from golden lines 211-248; decode()
// from lines 346-380. The only edits in decode(): opcode literals -> opc::
// names, and the switch condition is written `(unsigned)d.opcode` (as the
// golden execute() already did) instead of the bare ap_uint<7>.

// ------------------------------------------------------------
// Helper Functions: Immediate Extractors
// ------------------------------------------------------------
ap_int<32> sextI(ap_uint<32> insn) {
    #pragma HLS INLINE
    ap_int<12> imm12 = (ap_int<12>)(insn >> 20);
    return (ap_int<32>)imm12;
}

ap_int<32> sextS(ap_uint<32> insn) {
    #pragma HLS INLINE
    ap_uint<7> hi = insn.range(31,25);
    ap_uint<5> lo = insn.range(11,7);
    ap_uint<12> u = ((ap_uint<12>)hi << 5) | (ap_uint<12>)lo;
    ap_int<12> s = (ap_int<12>)u;
    return (ap_int<32>)s;
}

ap_int<32> sextB(ap_uint<32> insn) {
    #pragma HLS INLINE
    ap_uint<13> imm;
    imm[12]       = insn[31];
    imm[11]       = insn[7];
    imm.range(10,5) = insn.range(30,25);
    imm.range(4,1)  = insn.range(11,8);
    imm[0]          = 0;
    return (ap_int<32>)((ap_int<13>)imm);
}

ap_int<32> sextJ(ap_uint<32> insn) {
    #pragma HLS INLINE
    ap_uint<21> u = ((ap_uint<21>)insn[31]        << 20) |
                    ((ap_uint<21>)insn.range(30,21) << 1 ) |
                    ((ap_uint<21>)insn[20]        << 11) |
                    ((ap_uint<21>)insn.range(19,12) << 12);
    ap_int<21> s = (ap_int<21>)u;
    return (ap_int<32>)s;
}

// ------------------------------------------------------------
// Stage: Decode
// ------------------------------------------------------------
DecodeOut decode(const FetchOut& f) {
    #pragma HLS INLINE
    DecodeOut d;
    ap_uint<32> instr = f.instr;

    d.opcode = instr.range(6, 0);
    d.rd     = instr.range(11, 7);
    d.funct3 = instr.range(14, 12);
    d.rs1    = instr.range(19, 15);
    d.rs2    = instr.range(24, 20);
    d.funct7 = instr.range(31, 25);
#if CFG_AREA_CUT_DECODE_ONCE
    unsigned op = (unsigned)d.opcode;
    d.is_load    = (op == opc::LOAD);
    d.is_store   = (op == opc::STORE);
    d.is_op      = (op == opc::OP);
    d.is_opimm   = (op == opc::OP_IMM);
    d.is_lui     = (op == opc::LUI);
    d.is_auipc   = (op == opc::AUIPC);
    d.is_branch  = (op == opc::BRANCH);
    d.is_jal     = (op == opc::JAL);
    d.is_jalr    = (op == opc::JALR);
    d.is_system  = (op == opc::SYSTEM);
    d.is_amo     = (op == opc::AMO);
    d.is_miscmem = (op == opc::MISC_MEM);
    d.writes_rd  = d.is_op || d.is_opimm || d.is_load || d.is_lui || d.is_auipc ||
                   d.is_jal || d.is_jalr || d.is_system || d.is_amo;
#else
    d.instr  = instr;
#endif

    // Uniform Switch for Immediate Extraction
    switch ((unsigned)d.opcode) {
        case opc::STORE:  d.imm = sextS(instr); break; // Store
        case opc::BRANCH: d.imm = sextB(instr); break; // Branch
        case opc::JAL:    d.imm = sextJ(instr); break; // JAL
        case opc::AMO:    d.imm = 0; break;            // Atomics (No immediate)
        default:          d.imm = sextI(instr); break; // All others (I-type, JALR, Load, ALU-I)
    }

    d.pc = f.pc;
    d.rs1_val = (d.rs1 == 0) ? (ap_int<32>)0 : regfile[d.rs1];
#if CFG_REGFILE_RAM
    d.rs2_val = (d.rs2 == 0) ? (ap_int<32>)0 : regfile2[d.rs2];
#else
    d.rs2_val = (d.rs2 == 0) ? (ap_int<32>)0 : regfile[d.rs2];
#endif

    if (CORE_DEBUG) {
        std::cout << "[DECODE] Opcode=0x" << std::hex << (int)d.opcode
                  << " Rd=" << (int)d.rd << std::dec << "\n";
    }
    return d;
}

#endif // CORE_V2_STAGE_DECODE_H
