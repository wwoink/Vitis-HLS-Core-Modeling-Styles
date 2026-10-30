#ifndef CORE_V2_CORE_TYPES_H
#define CORE_V2_CORE_TYPES_H

#include <ap_int.h>
#include "config.h"
#include "isa.h"

// ============================================================================
// Inter-stage data and pipeline register types
// ============================================================================
// Section of core.cpp (single translation unit) -- see core.cpp.
// Moved verbatim from golden lines 38-83 (stage outputs) and 1112-1160
// (pipeline registers and bubble helpers). Field order and widths unchanged.

// ------------------------------------------------------------
// Strobe-backend data-memory word (CFG_DMEM_IMPL == CFG_DMEM_STROBE)
// ------------------------------------------------------------
// One ap_memory port of DMEM_STROBE_WORD_BITS-bit words. Layout on the port:
//   [31:0]   data (pre-shifted to its byte position within the word)
//   [35:32]  byte-write strobe, bit k enables byte k -- meaningful on writes
//            only; the glue drives 0 here on reads.
// Shared by core.cpp (top-level port type), stage_memory.h (dm_read/dm_write)
// and Testbench_elf_strobe.cpp (memory array), so it lives here and nowhere
// else. In the RAM the word is 32 bits; the strobe never gets stored.
constexpr int DMEM_DATA_BITS        = 32;
constexpr int DMEM_STROBE_BITS      = 4;
constexpr int DMEM_STROBE_WORD_BITS = DMEM_DATA_BITS + DMEM_STROBE_BITS;   // 36
typedef ap_uint<DMEM_STROBE_WORD_BITS> dmem_strobe_word_t;

// ------------------------------------------------------------
// Inter-Stage Data Structs
// ------------------------------------------------------------

struct FetchOut {
    ap_uint<32> instr;
    ap_uint<32> pc;
};

struct DecodeOut {
    ap_uint<7>  opcode;
    ap_uint<5>  rd;
    ap_uint<3>  funct3;
    ap_uint<5>  rs1;
    ap_uint<5>  rs2;
    ap_uint<7>  funct7;
    ap_int<32>  imm;
    ap_int<32>  pc;
    ap_int<32>  rs1_val;
    ap_int<32>  rs2_val;
#if CFG_AREA_CUT_DECODE_ONCE
    // One-hot major-opcode class, computed once in decode().
    bool is_load, is_store, is_op, is_opimm, is_lui, is_auipc;
    bool is_branch, is_jal, is_jalr, is_system, is_amo, is_miscmem;
    bool writes_rd;   // == opcode_writes_rd(opcode), for the hazard check
#else
    ap_uint<32> instr;
#endif
};

// Opcode-class test and instruction bit 30, independent of whether the class
// flags are carried (CFG_AREA_CUT_DECODE_ONCE) or the opcode is re-compared.
#if CFG_AREA_CUT_DECODE_ONCE
#define D_IS(d, flag, OPC) ((d).flag)
#define D_INSTR30(d)       ((d).funct7[5])
#else
#define D_IS(d, flag, OPC) ((d).opcode == opc::OPC)
#define D_INSTR30(d)       ((d).instr[30])
#endif

struct ExecOut {
#if CFG_TRACE_RETIRE
    ap_uint<32> dbg_pc;
#endif
    ap_int<32>  alu_result;
    ap_uint<5>  rd;
    bool        mem_read;
    bool        mem_write;
    bool        reg_write;
    ap_uint<3>  funct3;
    ap_int<32>  store_val;
    bool        is_trap;
    bool        is_atomic;
    ap_uint<5>  atomic_op;
    // Control signals
    bool        branch_taken;
#if CFG_RESOLVE_BRANCH_IN_EX
    // Branch/JAL/JALR redirect, consumed in the same iteration it is produced
    // (from next_ex_mem, never from the registered copy), so these do not
    // become pipeline registers.
    bool        br_redirect;
    ap_uint<32> br_target;
#endif
#if CFG_AREA_CUT_TRAP_TARGET_FLAG
    bool        is_mret;      // redirect to mepc (MRET) or mtvec (trap)
#else
    ap_uint<32> next_pc;
#endif
    bool        finished;
};

struct MemOut {
#if CFG_TRACE_RETIRE
    ap_uint<32> dbg_pc;
#endif
    ap_int<32>  value;
    ap_uint<5>  rd;
    bool        reg_write;
    bool        is_trap;
};

// ============================================================
// Pipeline Register Structs
// ============================================================
struct IFIDReg {
    bool valid;
    FetchOut data;
};

struct IDEXReg {
    bool valid;
    DecodeOut data;
};

struct EXMEMReg {
    bool valid;
    ExecOut data;
};

struct MEMWBReg {
    bool valid;
    MemOut data;
};

// ============================================================
// Bubble Helpers
// ============================================================
// No INLINE pragma in golden; none added here (see NOTES.md, pragma policy).
static IFIDReg make_ifid_bubble() {
    IFIDReg r;
    r.valid = false;
    return r;
}

static IDEXReg make_idex_bubble() {
    IDEXReg r;
    r.valid = false;
    return r;
}

static EXMEMReg make_exmem_bubble() {
    EXMEMReg r;
    r.valid = false;
    return r;
}

static MEMWBReg make_memwb_bubble() {
    MEMWBReg r;
    r.valid = false;
    return r;
}

#endif // CORE_V2_CORE_TYPES_H
