#ifndef CORE_V2_CONTROL_H
#define CORE_V2_CONTROL_H

#include <ap_int.h>
#include <iostream>
#include "config.h"
#include "isa.h"
#include "core_types.h"
#include "core_state.h"

// ============================================================================
// Pipeline control: forwarding, ID-stage redirect, hazard detection
// ============================================================================
// Section of core.cpp (single translation unit) -- see core.cpp.
//
// Moved from golden lines 1162-1277 (forwarding helpers, ID redirect) and
// 1372-1523 (hazard decode, hazard detection). Edits: opcode literals ->
// opc:: names; ENABLE_FORWARDING -> CFG_ENABLE_FORWARDING. Logic, priority
// order and stall conditions are unchanged. Functions that had no INLINE
// pragma in golden still have none.
//
// Phase-2 note: compute_id_redirect() is the point where a branch predictor
// would compare its prediction against the resolved outcome. Today there is no
// prediction, so every taken branch / JAL / JALR redirects.

// ============================================================
// Forwarding Helpers
// ============================================================
static bool can_forward_from_exmem(const EXMEMReg& ex_mem) {
    if (!ex_mem.valid) return false;
    if (!ex_mem.data.reg_write) return false;
    if (ex_mem.data.rd == 0) return false;

    // Do not forward load data from EX/MEM.
    // For loads, EX/MEM.alu_result is the address, not the loaded data.
    if (ex_mem.data.mem_read) return false;

    return true;
}

static bool can_forward_from_memwb(const MEMWBReg& mem_wb) {
    if (!mem_wb.valid) return false;
    if (!mem_wb.data.reg_write) return false;
    if (mem_wb.data.rd == 0) return false;
    if (mem_wb.data.is_trap) return false;

    return true;
}

// ============================================================
// ID-Stage Redirect Helpers
// ============================================================
struct IDRedirect {
    bool valid;
    ap_uint<32> next_pc;
};

static IDRedirect make_no_id_redirect() {
    IDRedirect r;
    r.valid = false;
    r.next_pc = 0;
    return r;
}

static bool is_id_resolved_control(ap_uint<7> opcode) {
    #pragma HLS INLINE
    return opcode == opc::BRANCH || // Branch
           opcode == opc::JAL    || // JAL
           opcode == opc::JALR;     // JALR
}

static ap_int<32> forward_value_to_id(ap_uint<5> rs,
                                      ap_int<32> reg_val,
                                      const EXMEMReg& ex_mem,
                                      const MEMWBReg& mem_wb) {
    #pragma HLS INLINE
    ap_int<32> v = reg_val;

#if CFG_ENABLE_FORWARDING
    if (rs != 0) {
        // Newest safe value has priority. Do not forward EX/MEM loads here
        // because EX/MEM.alu_result is the load address, not loaded data.
        if (can_forward_from_exmem(ex_mem) && rs == ex_mem.data.rd) {
            v = ex_mem.data.alu_result;
        }
#if !CFG_AREA_CUT_ID_FORWARD_DUP
        else if (can_forward_from_memwb(mem_wb) && rs == mem_wb.data.rd) {
            v = mem_wb.data.value;
        }
#endif
        // CFG_AREA_CUT_ID_FORWARD_DUP: the MEM/WB branch above is dead code.
        // The only caller of this function is compute_id_redirect(), always
        // invoked with `next_id_ex` (i.e. `reg_val` == decoded_id.data.rs1_val
        // / rs2_val), which run_decode_stage() already produced by applying
        // exactly this same can_forward_from_memwb(mem_wb) && rs ==
        // mem_wb.data.rd substitution (the WB->ID bypass, core.cpp). So when
        // the EX/MEM branch above does not fire, `v` (== reg_val) already
        // equals mem_wb.data.value under the same condition this branch
        // re-checks. Removing it does not change the value selected; it
        // removes one redundant 32-bit 2:1 mux per rs on the ID-redirect
        // path. See AREA_NOTES.md.
    }
#endif

    return v;
}

static IDRedirect compute_id_redirect(const IDEXReg& decoded_id,
                                      const EXMEMReg& ex_mem,
                                      const MEMWBReg& mem_wb) {
    #pragma HLS INLINE
    IDRedirect r = make_no_id_redirect();
    if (!decoded_id.valid) return r;

    DecodeOut d = decoded_id.data;
    bool op_jal    = D_IS(d, is_jal, JAL);
    bool op_jalr   = D_IS(d, is_jalr, JALR);
    bool op_branch = D_IS(d, is_branch, BRANCH);

    if (!(op_branch || op_jal || op_jalr)) {
        return r;
    }

    ap_int<32> rs1_val = forward_value_to_id(d.rs1, d.rs1_val, ex_mem, mem_wb);
    ap_int<32> rs2_val = forward_value_to_id(d.rs2, d.rs2_val, ex_mem, mem_wb);

    if (op_jal) { // JAL
        r.valid = true;
        r.next_pc = (ap_uint<32>)((ap_int<32>)d.pc + d.imm);
    } else if (op_jalr) { // JALR
        r.valid = true;
        r.next_pc = (ap_uint<32>)(((ap_int<32>)rs1_val + d.imm) & (~1));
    } else if (op_branch) { // Conditional branch
        bool taken = false;

        switch ((unsigned)d.funct3) {
            case 0x0: taken = (rs1_val == rs2_val); break; // BEQ
            case 0x1: taken = (rs1_val != rs2_val); break; // BNE
            case 0x4: taken = (rs1_val < rs2_val);  break; // BLT
            case 0x5: taken = (rs1_val >= rs2_val); break; // BGE
            case 0x6: taken = ((ap_uint<32>)rs1_val < (ap_uint<32>)rs2_val);  break; // BLTU
            case 0x7: taken = ((ap_uint<32>)rs1_val >= (ap_uint<32>)rs2_val); break; // BGEU
            default:  taken = false; break;
        }

        if (taken) {
            r.valid = true;
            r.next_pc = (ap_uint<32>)((ap_int<32>)d.pc + d.imm);
        }
    }

    if (CORE_DEBUG && r.valid) {
        std::cout << "[ID-REDIRECT] PC <= 0x" << std::hex << (unsigned)r.next_pc << std::dec << "\n";
    }

    return r;
}

// ============================================================
// Hazard Decode Helper
// ============================================================
struct HazardInfo {
    ap_uint<7> opcode;
    ap_uint<5> rs1;
    ap_uint<5> rs2;
    ap_uint<5> rd;
};

static HazardInfo get_hazard_info(const IFIDReg& if_id) {
    HazardInfo h{};
    h.opcode = 0;
    h.rs1 = 0;
    h.rs2 = 0;
    h.rd = 0;

    if (!if_id.valid) return h;

    ap_uint<32> instr = if_id.data.instr;
    h.opcode = instr.range(6, 0);
    h.rd     = instr.range(11, 7);
    h.rs1    = instr.range(19, 15);
    h.rs2    = instr.range(24, 20);

    return h;
}

// ------------------------------------------------------------
// Simple Hazard Handler
// ------------------------------------------------------------
// These tables are deliberately independent of CFG_ENABLE_A_EXT / M_EXT:
// the golden stalls on an AMO's rd whether or not the extension is enabled,
// and changing that would change cycle counts for programs containing AMOs.
static bool uses_rs1(ap_uint<7> opcode) {
    switch ((unsigned)opcode) {
        case opc::LUI:   // LUI
        case opc::AUIPC: // AUIPC
        case opc::JAL:   // JAL
            return false;
        default:
            return true;
    }
}

static bool uses_rs2(ap_uint<7> opcode) {
    switch ((unsigned)opcode) {
        case opc::OP:     // R-type
        case opc::STORE:  // Store
        case opc::BRANCH: // Branch
        case opc::AMO:    // Atomic
            return true;
        default:
            return false;
    }
}

static bool opcode_writes_rd(ap_uint<7> opcode) {
    switch ((unsigned)opcode) {
        case opc::OP:     // R-type
        case opc::OP_IMM: // I-type ALU
        case opc::LOAD:   // Load
        case opc::LUI:    // LUI
        case opc::AUIPC:  // AUIPC
        case opc::JAL:    // JAL
        case opc::JALR:   // JALR
        case opc::SYSTEM: // CSR reads may write rd
        case opc::AMO:    // Atomic
            return true;
        default:
            return false;
    }
}

static bool id_control_needs_early_operand(ap_uint<7> opcode) {
    #pragma HLS INLINE
    return opcode == opc::BRANCH || // branch compares rs1/rs2 in ID
           opcode == opc::JALR;     // JALR computes target from rs1 in ID
}

static bool decode_has_hazard(const IFIDReg& if_id,
                              const IDEXReg& id_ex,
                              const EXMEMReg& ex_mem) {
    if (!if_id.valid) return false;

    HazardInfo h = get_hazard_info(if_id);

    bool need_rs1 = uses_rs1(h.opcode) && (h.rs1 != 0);
    bool need_rs2 = uses_rs2(h.opcode) && (h.rs2 != 0);

    if (id_ex.valid && id_ex.data.rd != 0) {
        bool depends_on_idex =
            (need_rs1 && h.rs1 == id_ex.data.rd) ||
            (need_rs2 && h.rs2 == id_ex.data.rd);

#if CFG_ENABLE_FORWARDING
        // Normal dependent ALU instructions can usually wait until EX and
        // receive forwarded operands there. ID-resolved branches/JALR need
        // operands one stage earlier, so they must stall for any producer
        // currently in ID/EX. Loads also still create the normal load-use stall.
        bool idex_is_load = D_IS(id_ex.data, is_load, LOAD);
#if CFG_AREA_CUT_DECODE_ONCE
        bool idex_writes  = id_ex.data.writes_rd;
#else
        bool idex_writes  = opcode_writes_rd(id_ex.data.opcode);
#endif
#if CFG_RESOLVE_BRANCH_IN_EX
        // Branches and JALR take their operands in EX now, with forwarding.
        bool id_needs_early_operand = false;
#else
        bool id_needs_early_operand = id_control_needs_early_operand(h.opcode);
#endif

        if (depends_on_idex && (idex_is_load || (id_needs_early_operand && idex_writes))) {
            return true;
        }
#else
        // Without forwarding, any dependency on an ID/EX producer must stall.
        // (Golden wrote this table out again inline; it is the same set as
        // opcode_writes_rd(). Kept as a separate switch to stay textually
        // faithful -- see NOTES.md "Deferred opportunities".)
        bool ex_writes = false;

        switch ((unsigned)id_ex.data.opcode) {
            case opc::OP:
            case opc::OP_IMM:
            case opc::LOAD:
            case opc::LUI:
            case opc::AUIPC:
            case opc::JAL:
            case opc::JALR:
            case opc::SYSTEM:
            case opc::AMO:
                ex_writes = true;
                break;
            default:
                ex_writes = false;
                break;
        }

        if (depends_on_idex && ex_writes) {
            return true;
        }
#endif
    }

    if (ex_mem.valid && ex_mem.data.reg_write && ex_mem.data.rd != 0) {
        bool depends_on_exmem =
            (need_rs1 && h.rs1 == ex_mem.data.rd) ||
            (need_rs2 && h.rs2 == ex_mem.data.rd);

#if CFG_ENABLE_FORWARDING
        // With forwarding, only load-use from EX/MEM must stall.
        // ALU-style EX/MEM results can be forwarded into execute.
        if (depends_on_exmem && ex_mem.data.mem_read) {
            return true;
        }
#else
        // Without forwarding, any dependency on EX/MEM must stall.
        if (depends_on_exmem) {
            return true;
        }
#endif
    }

    return false;
}

#endif // CORE_V2_CONTROL_H
