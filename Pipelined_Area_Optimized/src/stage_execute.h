#ifndef CORE_V2_STAGE_EXECUTE_H
#define CORE_V2_STAGE_EXECUTE_H

#include <ap_int.h>
#include <cstdint>
#include <iostream>
#include "config.h"
#include "isa.h"
#include "core_types.h"
#include "core_state.h"
#include "csr.h"

// ============================================================================
// Stage: Execute
// ============================================================================
// Section of core.cpp (single translation unit) -- see core.cpp.
//
// Golden lines 385-742 were one 378-line function: an ExecOut initializer
// followed by a switch on the major opcode with the per-class logic written
// inline. Here every non-trivial case body is its own `static inline` helper
// carrying `#pragma HLS INLINE`, and execute() is the dispatcher. The helpers
// take `ExecOut& e` and write exactly the fields the golden case body wrote.
//
// BRIEF constraint 2: these helpers MUST inline. Every one carries the INLINE
// pragma so no registered function boundary is introduced inside the loop.
//
// Helper -> golden lines:
//   exec_raise_trap   common tail of 553-560, 577-584, 705-711, 728-735
//   exec_atomic       406-421
//   exec_muldiv       447-506
//   exec_rtype        422-513
//   exec_itype        520-543
//   exec_load         544-567
//   exec_store        568-590
//   exec_priv         624-664   (SYSTEM, funct3 == 0)
//   exec_csr          665-702   (SYSTEM, funct3 != 0)
//   exec_system       615-713
//   exec_fence        714-726
//   execute           385-405, 514-519, 591-614, 736-742 (dispatcher)

// ------------------------------------------------------------
// Trap entry
// ------------------------------------------------------------
// The golden wrote this five-statement sequence at four sites. Assignment
// order differs from golden at each site; the assignments are to independent
// locations, so the result is identical. csr_mtval is NOT written here: the
// golden writes it only for the two misaligned-access traps (callers do it).
//
// With CFG_ENABLE_TRAPS == 0 the instruction is still squashed (is_trap,
// reg_write = false) but nothing is vectored: see config.h.
static inline void exec_raise_trap(ExecOut& e, ap_int<32> trap_pc, ap_uint<32> cause) {
    #pragma HLS INLINE
    e.is_trap   = true;
    e.reg_write = false;
    if (CFG_ENABLE_TRAPS) {
        csr_mepc       = trap_pc;
        csr_mcause     = cause;
#if CFG_AREA_CUT_TRAP_TARGET_FLAG
        e.is_mret      = false;
#else
        e.next_pc      = csr_mtvec;
#endif
        e.branch_taken = true;
    }
}

// ------------------------------------------------------------
// 0x2F  A-Extension (Atomics)
// ------------------------------------------------------------
// Note: with the extension disabled, or with a bad funct3, the golden sets
// is_trap WITHOUT vectoring (no mepc/mcause/next_pc). Preserved as-is; see
// NOTES.md "Deferred opportunities".
static inline void exec_atomic(const DecodeOut& d, ExecOut& e) {
    #pragma HLS INLINE
    ap_int<32> rs1_val = d.rs1_val;
    ap_int<32> rs2_val = d.rs2_val;

    if (CFG_ENABLE_A_EXT) {
        if (d.funct3 == 0x2) {
            e.is_atomic  = true;
            e.atomic_op  = d.funct7.range(6, 2);
            e.alu_result = rs1_val; // Memory Address
            e.store_val  = rs2_val;
            e.reg_write  = true;
        } else {
            e.is_trap = true;
        }
    } else {
        e.is_trap = true;
    }
}

// ------------------------------------------------------------
// 0x33 / funct7 0x01  M-Extension (MUL, DIV, REM)
// ------------------------------------------------------------
// Carried over verbatim from golden. Never validated (BRIEF: M is not
// implemented); CFG_ENABLE_M_EXT defaults to 0 and the block folds away.
static inline void exec_muldiv(const DecodeOut& d, ExecOut& e) {
    #pragma HLS INLINE
    ap_int<32> rs1_val = d.rs1_val;
    ap_int<32> rs2_val = d.rs2_val;

    if (CFG_ENABLE_M_EXT) {
        bool is_div  = (d.funct3 == 0x4);
        bool is_divu = (d.funct3 == 0x5);
        bool is_rem  = (d.funct3 == 0x6);
        bool is_remu = (d.funct3 == 0x7);

        bool is_div_op = is_div || is_divu || is_rem || is_remu;
        bool is_signed = is_div || is_rem;

        bool sign_a = rs1_val[31];
        bool sign_b = rs2_val[31];

        ap_uint<32> u_a = (is_signed && sign_a) ? (ap_uint<32>)(-rs1_val) : (ap_uint<32>)rs1_val;
        ap_uint<32> u_b = (is_signed && sign_b) ? (ap_uint<32>)(-rs2_val) : (ap_uint<32>)rs2_val;

        ap_uint<32> u_quot = 0;
        ap_uint<32> u_rem  = 0;

        if (is_div_op) {
            if (u_b != 0) {
                u_quot = u_a / u_b;
                u_rem = u_a - (u_quot * u_b);
            } else {
                u_quot = -1;
                u_rem  = u_a;
            }
        }

        ap_int<32> res_div = 0;
        ap_int<32> res_rem = 0;

        if (is_signed) {
            res_div = ((sign_a ^ sign_b) && u_b != 0) ? (ap_int<32>)-u_quot : (ap_int<32>)u_quot;
            res_rem = (sign_a && u_b != 0) ? (ap_int<32>)-u_rem : (ap_int<32>)u_rem;

            if (u_b == 1 && sign_b && !sign_a && rs1_val == (ap_int<32>)0x80000000) {
                res_div = rs1_val;
                res_rem = 0;
            }
        } else {
            res_div = (ap_int<32>)u_quot;
            res_rem = (ap_int<32>)u_rem;
        }

        switch ((unsigned)d.funct3) {
            case 0x0: e.alu_result = rs1_val * rs2_val; break; // MUL
            case 0x1: e.alu_result = (ap_int<32>)(((ap_int<64>)rs1_val * (ap_int<64>)rs2_val) >> 32); break; // MULH
            case 0x2: e.alu_result = (ap_int<32>)(((ap_int<64>)rs1_val * (ap_uint<64>)((ap_uint<32>)rs2_val)) >> 32); break; // MULHSU
            case 0x3: e.alu_result = (ap_int<32>)(((ap_uint<64>)((ap_uint<32>)rs1_val) * (ap_uint<64>)((ap_uint<32>)rs2_val)) >> 32); break; // MULHU
            case 0x4: e.alu_result = res_div; break; // DIV
            case 0x5: e.alu_result = res_div; break; // DIVU
            case 0x6: e.alu_result = res_rem; break; // REM
            case 0x7: e.alu_result = res_rem; break; // REMU
        }
    } else {
        e.reg_write = false;
        e.is_trap = true;
    }
}

// ------------------------------------------------------------
// Shared ALU datapath (CFG_AREA_CUT_SHARED_SHIFTER / _SHARED_ALU)
// ------------------------------------------------------------
// Built once per execute() and handed to the R-type, I-type, load and store
// helpers. With a switch off, the matching fields are never read and fold away.
struct AluShared {
    ap_int<32> sum;   // rs1 + B, or rs1 - rs2 for SUB
    bool       lt;    // rs1 <  B, signed
    bool       ltu;   // rs1 <  B, unsigned
    ap_int<32> x_or;  // rs1 ^ B
    ap_int<32> o_r;   // rs1 | B
    ap_int<32> a_nd;  // rs1 & B
    ap_int<32> sh;    // SLL / SRL / SRA of rs1 by B[4:0]
};

// U-type immediate. Golden: instr & 0xFFFFF000. Without the instruction word
// the same 20 bits are {funct7, rs2, rs1, funct3}.
static inline ap_int<32> u_imm(const DecodeOut& d) {
    #pragma HLS INLINE
#if CFG_AREA_CUT_DECODE_ONCE
    ap_uint<20> hi = (d.funct7, d.rs2, d.rs1, d.funct3);
    return (ap_int<32>)((ap_uint<32>)hi << 12);
#else
    return (ap_int<32>)(d.instr & 0xFFFFF000);
#endif
}

static inline AluShared build_alu_shared(const DecodeOut& d) {
    #pragma HLS INLINE
    AluShared s;
    s.sum = 0; s.lt = false; s.ltu = false;
    s.x_or = 0; s.o_r = 0; s.a_nd = 0; s.sh = 0;
#if CFG_AREA_CUT_SHARED_ALU || CFG_AREA_CUT_SHARED_SHIFTER
    ap_int<32> a = d.rs1_val;
    ap_int<32> b = D_IS(d, is_op, OP) ? d.rs2_val : d.imm;
#endif
#if CFG_AREA_CUT_SHARED_ALU
    // One adder: SUB is A + ~B + 1. Only R-type funct7[5] subtracts.
    bool sub = D_IS(d, is_op, OP) && D_INSTR30(d);
    ap_uint<32> bx = sub ? (ap_uint<32>)~(ap_uint<32>)b : (ap_uint<32>)b;
    s.sum  = (ap_int<32>)((ap_uint<32>)a + bx + (ap_uint<32>)(sub ? 1 : 0));
    s.lt   = (a < b);
    s.ltu  = ((ap_uint<32>)a < (ap_uint<32>)b);
    s.x_or = a ^ b;
    s.o_r  = a | b;
    s.a_nd = a & b;
#endif
#if CFG_AREA_CUT_SHARED_SHIFTER
    // One right shifter. Left shifts reverse the operand in and the result
    // out. SRA fills with rs1[31]; a left shift never sign-fills.
    ap_uint<5>  shamt = ((ap_uint<32>)b).range(4, 0);
    bool        left  = (d.funct3 == 0x1);
    bool        arith = D_INSTR30(d) && !left;
    ap_uint<32> ua    = (ap_uint<32>)a;
    ap_uint<32> rev_in;
    for (int i = 0; i < 32; i++) rev_in[i] = ua[31 - i];
    ap_uint<32> src   = left ? rev_in : ua;
    ap_int<33>  ext   = (ap_int<33>)(((ap_uint<33>)(arith && ua[31]) << 32) | (ap_uint<33>)src);
    ap_uint<32> r     = (ap_uint<32>)((ext >> shamt).range(31, 0));
    ap_uint<32> rev_out;
    for (int i = 0; i < 32; i++) rev_out[i] = r[31 - i];
    s.sh = (ap_int<32>)(left ? rev_out : r);
#endif
    return s;
}

#if CFG_AREA_CUT_SHARED_ALU
#define ALU_SEL(shared, local)   (shared)
#else
#define ALU_SEL(shared, local)   (local)
#endif
#if CFG_AREA_CUT_SHARED_SHIFTER
#define SHIFT_SEL(shared, local) (shared)
#else
#define SHIFT_SEL(shared, local) (local)
#endif

// ------------------------------------------------------------
// 0x33  R-type
// ------------------------------------------------------------
static inline void exec_rtype(const DecodeOut& d, ExecOut& e, const AluShared& s) {
    #pragma HLS INLINE
    ap_int<32> rs1_val = d.rs1_val;
    ap_int<32> rs2_val = d.rs2_val;

    ap_uint<5> shamt = rs2_val.range(4,0);
    e.reg_write = true;

    switch ((unsigned)d.funct7) {
        case 0x00:
            switch ((unsigned)d.funct3) {
                case 0x0: e.alu_result = ALU_SEL(s.sum, rs1_val + rs2_val); break; // ADD
                case 0x1: e.alu_result = SHIFT_SEL(s.sh, rs1_val << shamt);  break; // SLL
                case 0x2: e.alu_result = ALU_SEL(s.lt, (rs1_val < rs2_val)) ? 1 : 0; break; // SLT
                case 0x3: e.alu_result = ALU_SEL(s.ltu, ((ap_uint<32>)rs1_val < (ap_uint<32>)rs2_val)) ? 1 : 0; break; // SLTU
                case 0x4: e.alu_result = ALU_SEL(s.x_or, rs1_val ^ rs2_val); break; // XOR
                case 0x5: e.alu_result = SHIFT_SEL(s.sh, (ap_int<32>)((ap_uint<32>)rs1_val >> shamt)); break; // SRL
                case 0x6: e.alu_result = ALU_SEL(s.o_r, rs1_val | rs2_val); break; // OR
                case 0x7: e.alu_result = ALU_SEL(s.a_nd, rs1_val & rs2_val); break; // AND
                default:  e.reg_write = false; e.is_trap = true; break;
            }
            break;
        case 0x20:
            switch ((unsigned)d.funct3) {
                case 0x0: e.alu_result = ALU_SEL(s.sum, rs1_val - rs2_val); break; // SUB
                case 0x5: e.alu_result = SHIFT_SEL(s.sh, rs1_val >> shamt); break; // SRA
                default:  e.reg_write = false; e.is_trap = true; break;
            }
            break;
        case 0x01: // M-Extension (MUL, DIV, REM)
            exec_muldiv(d, e);
            break;
        default:
            e.reg_write = false;
            e.is_trap = true;
            break;
    }
}

// ------------------------------------------------------------
// 0x13  I-type ALU
// ------------------------------------------------------------
static inline void exec_itype(const DecodeOut& d, ExecOut& e, const AluShared& s) {
    #pragma HLS INLINE
    ap_int<32> rs1_val = d.rs1_val;

    if (d.rd == 0 && d.rs1 == 0 && d.imm == 0) { // NOP
        e.reg_write = false;
    } else {
        e.reg_write = true;
    }
    ap_uint<5> shamt = d.imm.range(4,0);

    switch ((unsigned)d.funct3) {
        case 0x0: e.alu_result = ALU_SEL(s.sum, rs1_val + d.imm); break; // ADDI
        case 0x1: e.alu_result = SHIFT_SEL(s.sh, rs1_val << shamt);  break; // SLLI
        case 0x2: e.alu_result = ALU_SEL(s.lt, (rs1_val < d.imm)) ? 1 : 0; break; // SLTI
        case 0x3: e.alu_result = ALU_SEL(s.ltu, ((ap_uint<32>)rs1_val < (ap_uint<32>)d.imm)) ? 1 : 0; break; // SLTIU
        case 0x4: e.alu_result = ALU_SEL(s.x_or, rs1_val ^ d.imm); break; // XORI
        case 0x5:
            if (CFG_AREA_CUT_SHARED_SHIFTER) e.alu_result = s.sh; // SRLI / SRAI
            else if (D_INSTR30(d) == 0) e.alu_result = (ap_uint<32>)rs1_val >> shamt; // SRLI
            else e.alu_result = rs1_val >> shamt; // SRAI
            break;
        case 0x6: e.alu_result = ALU_SEL(s.o_r, rs1_val | d.imm); break; // ORI
        case 0x7: e.alu_result = ALU_SEL(s.a_nd, rs1_val & d.imm); break; // ANDI
        default: e.reg_write = false; e.is_trap = true; break;
    }
}

// ------------------------------------------------------------
// 0x03  Load
// ------------------------------------------------------------
static inline void exec_load(const DecodeOut& d, ExecOut& e, const AluShared& s) {
    #pragma HLS INLINE
    ap_int<32> rs1_val = d.rs1_val;
    ap_int<32> addr = ALU_SEL(s.sum, rs1_val + d.imm);

    // Alignment check: LW needs 4-byte, LH/LHU need 2-byte alignment.
    // LB/LBU are always aligned. Misaligned loads trap (mcause 4).
    unsigned align_mask = 0;
    if (d.funct3 == 0x2)                          align_mask = 0x3; // LW
    else if (d.funct3 == 0x1 || d.funct3 == 0x5)  align_mask = 0x1; // LH/LHU

    if (((unsigned)addr & align_mask) != 0) {
        exec_raise_trap(e, d.pc, mcause::LOAD_MISALIGNED);
        if (CFG_ENABLE_TRAPS) csr_mtval = (ap_uint<32>)addr;
    } else {
        e.alu_result = addr;
        e.mem_read   = true;
        e.reg_write  = true;
    }
}

// ------------------------------------------------------------
// 0x23  Store
// ------------------------------------------------------------
static inline void exec_store(const DecodeOut& d, ExecOut& e, const AluShared& s) {
    #pragma HLS INLINE
    ap_int<32> rs1_val = d.rs1_val;
    ap_int<32> addr = ALU_SEL(s.sum, rs1_val + d.imm);

    // Alignment check: SW needs 4-byte, SH needs 2-byte alignment.
    // SB is always aligned. Misaligned stores trap (mcause 6).
    unsigned align_mask = 0;
    if (d.funct3 == 0x2)       align_mask = 0x3; // SW
    else if (d.funct3 == 0x1)  align_mask = 0x1; // SH

    if (((unsigned)addr & align_mask) != 0) {
        exec_raise_trap(e, d.pc, mcause::STORE_MISALIGNED);
        if (CFG_ENABLE_TRAPS) csr_mtval = (ap_uint<32>)addr;
    } else {
        e.alu_result = addr;
        e.mem_write  = true;
    }
}

// ------------------------------------------------------------
// 0x73 / funct3 0  ECALL, EBREAK, WFI, MRET
// ------------------------------------------------------------
// Sets e.is_trap and trap_cause for ECALL/EBREAK; exec_system() vectors
// afterwards. Any other imm with funct3 == 0 (SRET, URET, ...) falls through
// as a no-op, exactly as in golden.
static inline void exec_priv(const DecodeOut& d, ExecOut& e, ap_uint<32>& trap_cause) {
    #pragma HLS INLINE
    if (d.imm == 0x000) {
        #ifndef __SYNTHESIS__
        if (regfile[17] == 93) {
            e.finished = true;
            std::cout << "[CORE DEBUG] Exit Condition Met! Stopping Simulation." << std::endl;
        }
        #endif
        e.is_trap = true;
        trap_cause = mcause::ECALL_M;
    } // ECALL
    else if (d.imm == 0x001) { e.is_trap = true; trap_cause = mcause::BREAKPOINT; } // EBREAK
    else if (d.imm == 0x105) { // WFI (Wait For Interrupt)
        #ifndef __SYNTHESIS__
        bool global_enable = (csr_mstatus >> 3) & 1;
        bool timer_enable  = (csr_mie >> 7) & 1;

        if (csr_mcycle > 500000) {
            mtimecmp = csr_mcycle + 100;

            std::cout << "[SIM-HACK] WFI at Cycle " << std::hex << (uint64_t)csr_mcycle
                      << " | MIE (Global): " << (int)global_enable
                      << " | MTIE (Timer): " << (int)timer_enable
                      << std::dec << std::endl << std::flush;
        }
        #endif
    }
    else if (d.imm == 0x302) { // MRET
        if (CFG_ENABLE_TRAPS) {
#if CFG_AREA_CUT_TRAP_TARGET_FLAG
            e.is_mret = true;
#else
            e.next_pc = (ap_uint<32>)csr_mepc;
#endif
            e.branch_taken = true;

            bool mpie = (csr_mstatus >> 7) & 1;
            if(mpie) csr_mstatus |= (1 << 3);
            else     csr_mstatus &= ~(1 << 3);
            csr_mstatus |= (1 << 7);

            e.reg_write = false;
            if(CORE_DEBUG) std::cout << "[MRET] Returning to 0x" << std::hex << (int)csr_mepc << std::dec << "\n";
        } else {
            // No trap machinery: nothing to return to. Treat as illegal.
            e.is_trap = true;
            trap_cause = mcause::ILLEGAL_INSTR;
        }
    }
}

// ------------------------------------------------------------
// 0x73 / funct3 != 0  CSRRW, CSRRS, CSRRC, CSRRWI, CSRRSI, CSRRCI
// ------------------------------------------------------------
// The golden computed csr_read_val once before its switch; csr_read() is a
// pure function of the CSR state, so computing it here is equivalent.
// funct3 == 4 is not a CSR encoding and takes the default (illegal), as the
// golden default: did.
static inline void exec_csr(const DecodeOut& d, ExecOut& e, unsigned csr_addr, ap_uint<32>& trap_cause) {
    #pragma HLS INLINE
    ap_int<32> rs1_val = d.rs1_val;
    ap_uint<5> rs1_imm = d.rs1;

    ap_uint<32> csr_read_val = csr_read(csr_addr);

#if CFG_AREA_CUT_CSR_ONE_WRITE
    // funct3: bit 2 selects the zero-extended uimm (rs1 field) over rs1_val;
    // bits 1:0 are 1 write / 2 set / 3 clear. Set and clear write only when
    // the rs1 field is nonzero -- the same test for register and immediate
    // forms, since rs1_imm is that field. funct3 == 4 is illegal.
    if (d.funct3 == 0x4) {
        e.is_trap = true;
        trap_cause = mcause::ILLEGAL_INSTR;
    } else {
        ap_uint<32> src = d.funct3[2] ? (ap_uint<32>)rs1_imm : (ap_uint<32>)rs1_val;
        ap_uint<2>  op  = d.funct3.range(1, 0);
        ap_uint<32> wval = (op == 1) ? src
                         : (op == 2) ? (ap_uint<32>)(csr_read_val | src)
                         :             (ap_uint<32>)(csr_read_val & ~src);
        e.alu_result = csr_read_val;
        e.reg_write  = (d.rd != 0);
        if (op == 1 || d.rs1 != 0) csr_write(csr_addr, wval);
    }
#else
    switch ((unsigned)d.funct3) {
        case 0x1: // CSRRW
            e.alu_result = csr_read_val;
            e.reg_write = (d.rd != 0);
            csr_write(csr_addr, (ap_uint<32>)rs1_val);
            break;
        case 0x2: // CSRRS
            e.alu_result = csr_read_val;
            e.reg_write = (d.rd != 0);
            if (d.rs1 != 0)
                csr_write(csr_addr, csr_read_val | (ap_uint<32>)rs1_val);
            break;
        case 0x3: // CSRRC
            e.alu_result = csr_read_val;
            e.reg_write = (d.rd != 0);
            if (d.rs1 != 0)
                csr_write(csr_addr, csr_read_val & ~(ap_uint<32>)rs1_val);
            break;
        case 0x5: // CSRRWI
            e.alu_result = csr_read_val;
            e.reg_write = (d.rd != 0);
            csr_write(csr_addr, (ap_uint<32>)rs1_imm);
            break;
        case 0x6: // CSRRSI
            e.alu_result = csr_read_val;
            e.reg_write = (d.rd != 0);
            if (rs1_imm != 0)
                csr_write(csr_addr, csr_read_val | (ap_uint<32>)rs1_imm);
            break;
        case 0x7: // CSRRCI
            e.alu_result = csr_read_val;
            e.reg_write = (d.rd != 0);
            if (rs1_imm != 0)
                csr_write(csr_addr, csr_read_val & ~(ap_uint<32>)rs1_imm);
            break;
        default:
            e.is_trap = true;
            trap_cause = mcause::ILLEGAL_INSTR;
            break;
    }
#endif
}

// ------------------------------------------------------------
// 0x73  System
// ------------------------------------------------------------
// Golden: one switch on funct3 with case 0 (privileged ops), cases 1-3/5-7
// (CSR ops) and a default (illegal). Here case 0 and the rest are separated so
// the CSR half can be compiled out by CFG_ENABLE_ZICSR. With the default
// configuration the reachable paths are exactly the golden ones.
static inline void exec_system(const DecodeOut& d, ExecOut& e) {
    #pragma HLS INLINE
    unsigned csr_addr = d.imm.range(11,0);
    ap_uint<32> trap_cause = 0;

    e.reg_write = false;

    if (d.funct3 == 0x0) {
        exec_priv(d, e, trap_cause);
    } else if (CFG_ENABLE_ZICSR) {
        exec_csr(d, e, csr_addr, trap_cause);
    } else {
        e.is_trap = true;
        trap_cause = mcause::ILLEGAL_INSTR;
    }

    if (e.is_trap) {
        exec_raise_trap(e, d.pc, trap_cause);
    }
}

// ------------------------------------------------------------
// 0x0F  FENCE and FENCE.I
// ------------------------------------------------------------
static inline void exec_fence(const DecodeOut& d, ExecOut& e) {
    #pragma HLS INLINE
    e.reg_write = false;

    switch ((unsigned)d.funct3) {
        case 0x1: // FENCE.I
            if(CORE_DEBUG) std::cout << "[FENCE.I] Synchronizing Instruction Stream\n";
            break;
        default: // FENCE
            if(CORE_DEBUG) std::cout << "[FENCE] Memory Barrier\n";
            break;
    }
}

// ------------------------------------------------------------
// Dispatcher
// ------------------------------------------------------------
ExecOut execute(const DecodeOut& d) {
    #pragma HLS INLINE
    ap_int<32> rs2_val = d.rs2_val;

    ExecOut e;
#if CFG_TRACE_RETIRE
    e.dbg_pc       = (ap_uint<32>)d.pc;
#endif
    e.alu_result   = 0;
    e.rd           = d.rd;
    e.mem_read     = false;
    e.mem_write    = false;
    e.reg_write    = false;
    e.store_val    = rs2_val;
    e.funct3       = d.funct3;
    e.is_trap      = false;
    e.is_atomic    = false;
    e.atomic_op    = 0;
    e.branch_taken = false;
#if CFG_RESOLVE_BRANCH_IN_EX
    e.br_redirect  = false;
    e.br_target    = 0;
#endif
#if CFG_AREA_CUT_TRAP_TARGET_FLAG
    e.is_mret      = false;
#else
    e.next_pc      = 0;
#endif
    e.finished     = false;

    AluShared s = build_alu_shared(d);

#if CFG_AREA_CUT_DECODE_ONCE
    // Same case bodies as the switch below, selected by the decode flags.
    if (d.is_amo) {
        exec_atomic(d, e);
    } else if (d.is_op) {
        exec_rtype(d, e, s);
    } else if (d.is_auipc) {
        e.alu_result = (ap_int<32>)d.pc + u_imm(d);
        e.reg_write  = (d.rd != 0);
    } else if (d.is_opimm) {
        exec_itype(d, e, s);
    } else if (d.is_load) {
        exec_load(d, e, s);
    } else if (d.is_store) {
        exec_store(d, e, s);
    } else if (d.is_branch) {
        e.reg_write = false;
    } else if (d.is_jal || d.is_jalr) {
        e.alu_result = (ap_int<32>)(d.pc + 4);
        e.reg_write  = (d.rd != 0);
    } else if (d.is_lui) {
        e.alu_result = u_imm(d);
        e.reg_write  = (d.rd != 0);
    } else if (d.is_system) {
        exec_system(d, e);
    } else if (d.is_miscmem) {
        exec_fence(d, e);
    } else {
        exec_raise_trap(e, d.pc, mcause::ILLEGAL_INSTR);
    }
#else
    switch ((unsigned)d.opcode) {
    case opc::AMO:
        exec_atomic(d, e);
        break;
    case opc::OP:
        exec_rtype(d, e, s);
        break;
    case opc::AUIPC: {
        e.alu_result = (ap_int<32>)d.pc + u_imm(d);
        e.reg_write  = (d.rd != 0);
        break;
    }
    case opc::OP_IMM:
        exec_itype(d, e, s);
        break;
    case opc::LOAD:
        exec_load(d, e, s);
        break;
    case opc::STORE:
        exec_store(d, e, s);
        break;
    case opc::BRANCH: {
#if CFG_RESOLVE_BRANCH_IN_EX
        // Resolved here, on operands that went through EX forwarding.
        bool taken = false;
        switch ((unsigned)d.funct3) {
            case 0x0: taken = (d.rs1_val == rs2_val); break; // BEQ
            case 0x1: taken = (d.rs1_val != rs2_val); break; // BNE
            case 0x4: taken = (d.rs1_val <  rs2_val); break; // BLT
            case 0x5: taken = (d.rs1_val >= rs2_val); break; // BGE
            case 0x6: taken = ((ap_uint<32>)d.rs1_val <  (ap_uint<32>)rs2_val); break; // BLTU
            case 0x7: taken = ((ap_uint<32>)d.rs1_val >= (ap_uint<32>)rs2_val); break; // BGEU
            default:  taken = false; break;
        }
        if (taken) {
            e.br_redirect = true;
            e.br_target   = (ap_uint<32>)((ap_int<32>)d.pc + d.imm);
        }
#endif
        // Direction and target are resolved in ID unless the switch above is
        // on; either way the branch retires here writing no register.
        e.reg_write = false;
        break;
    }
    case opc::JAL:
    case opc::JALR: {
        // The redirect is resolved in ID. EX still produces rd = PC + 4.
        // (Golden had two identical case bodies; merged.)
        e.alu_result    = (ap_int<32>)(d.pc + 4);
        e.reg_write     = (d.rd != 0);
#if CFG_RESOLVE_BRANCH_IN_EX
        e.br_redirect = true;
        e.br_target   = D_IS(d, is_jal, JAL)
                      ? (ap_uint<32>)((ap_int<32>)d.pc + d.imm)
                      : (ap_uint<32>)(((ap_int<32>)d.rs1_val + d.imm) & (~1));
#endif
        break;
    }
    case opc::LUI: {
        e.alu_result = u_imm(d);
        e.reg_write  = (d.rd != 0);
        break;
    }
    case opc::SYSTEM:
        exec_system(d, e);
        break;
    case opc::MISC_MEM:
        exec_fence(d, e);
        break;
    default:
        exec_raise_trap(e, d.pc, mcause::ILLEGAL_INSTR);
        break;
    }
#endif

    if (CORE_DEBUG) {
        std::cout << "[EXEC] ALU=0x" << std::hex << (int)e.alu_result << std::dec << "\n";
    }
    return e;
}

#endif // CORE_V2_STAGE_EXECUTE_H
