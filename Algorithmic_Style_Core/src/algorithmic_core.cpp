// ============================================================================
// Algorithmic RISC-V Core (RV32I[A], M-mode)
// ============================================================================
//
// This is the "algorithmic" counterpart to the structural pipelined core in
// onchip_core.cpp. The philosophy is deliberately different:
//
//   * The structural core DESCRIBES THE HARDWARE: it declares IF/ID..MEM/WB
//     pipeline registers, forwarding muxes, a hazard detector, and flush
//     logic. The programmer builds the pipeline by hand; HLS maps it 1:1.
//
//   * This core DESCRIBES THE ALGORITHM: it executes one instruction, from
//     fetch to writeback, as straight-line sequential code -- exactly the way
//     an ISA reference simulator would. There are NO pipeline registers, NO
//     forwarding network, and NO hazard logic, because a strictly sequential
//     "one instruction fully retires before the next begins" semantics has no
//     hazards to resolve.
//
// The loop is then handed to HLS with `#pragma HLS PIPELINE`. HLS performs the
// dependence analysis on the loop-carried state (pc, regfile, memory) and
// builds whatever bypassing the schedule requires to overlap iterations. The
// achievable II is discovered by the tool, not engineered by the programmer.
//
// Expect a HIGHER II than the hand-built pipeline: the next-PC recurrence
// (fetch -> decode -> execute -> next_pc -> fetch) is a tight loop-carried
// dependency that cannot be overlapped without speculation. That gap is the
// point of the experiment, and it is what motivates a Tomasulo/scoreboard
// design as the next step.
//
// The top-level interface, memory map, CSR set, atomics, and HTIF/tohost
// completion protocol are kept identical to onchip_core.cpp so the existing
// Testbench_elf.cpp runs unchanged and cycle counts can be compared directly.
// ============================================================================

#include <ap_int.h>
#include <iostream>
#include <cstring>
#include <cstdio>
#include "core.h"

// ------------------------------------------------------------
// Global Debug Switch (toggled from the testbench in C-sim)
// ------------------------------------------------------------
#ifdef __SYNTHESIS__
#define CORE_DEBUG false
#else
bool CORE_DEBUG = true;
#endif

#define ZERO_BASE_TEST 1

// ------------------------------------------------------------
// Feature toggles (pruned at synthesis when false)
// ------------------------------------------------------------
const bool ENABLE_M_EXTENSION = false;
const bool ENABLE_A_EXTENSION = true;

// Completion via odd write to 0x80001000 <tohost>.
#define ENABLE_TOHOST_EXIT 1
// Even write to <tohost> is acknowledged by writing 1 to <fromhost>.
#define ENABLE_HTIF_EMULATION 1
// Stop the core the moment an instruction traps (useful for bring-up).
#define EXIT_ON_TRAP 0

// ------------------------------------------------------------
// Address translation: byte address -> word index.
//   Synthesis / zero-base test: fold DRAM_BASE and 0 to the same window.
// ------------------------------------------------------------
static unsigned addr_to_idx(unsigned byte_addr) {
    #pragma HLS INLINE
    #if ZERO_BASE_TEST
        if (byte_addr >= DRAM_BASE) return (byte_addr - DRAM_BASE) >> 2;
        else                        return byte_addr >> 2;
    #else
        #ifdef __SYNTHESIS__
            return byte_addr >> 2;
        #else
            return ((byte_addr & 0x07FFFFFF) - (DRAM_BASE & 0x07FFFFFF)) >> 2;
        #endif
    #endif
}

// ------------------------------------------------------------
// Architectural State (the only loop-carried state of the algorithm)
// ------------------------------------------------------------
#ifdef __SYNTHESIS__
    ap_uint<32> pc = 0x80000000;
#else
    ap_uint<32> pc = 0;
#endif
ap_int<32>  regfile[32];
bool        is_finished = false;

// LR/SC reservation
ap_uint<32> lr_addr  = 0;
bool        lr_valid = false;

// CSRs
ap_uint<32> csr_mtvec = 0, csr_mepc = 0, csr_mcause = 0, csr_mscratch = 0;
ap_uint<64> csr_mcycle = 0, csr_minstret = 0;
ap_uint<32> csr_mstatus = 0;
ap_uint<32> csr_mie = 0, csr_mip = 0;
ap_uint<64> mtimecmp = 0xFFFFFFFFFFFFFFFF;
ap_uint<32> csr_mtval = 0, csr_medeleg = 0, csr_mideleg = 0;
ap_uint<32> csr_mcountinhibit = 0, csr_satp = 0;

// Provided by the testbench / loader
ap_uint<32> ENTRY_PC;
ap_uint<32> DTB_ADDR;

// ------------------------------------------------------------
// Software init (C-sim path; synthesis re-inits inside riscv_step)
// ------------------------------------------------------------
void riscv_init() {
    pc = ENTRY_PC;
    for (int i = 0; i < 32; i++) regfile[i] = 0;
    regfile[1]  = (ap_int<32>)0xDEADBEEF;
    regfile[2]  = (ap_int<32>)(unsigned)DMEM_STACK_TOP;
    regfile[10] = 0;
    regfile[11] = 0x80800000;

    is_finished = false;
    csr_mcycle = 0; csr_minstret = 0; csr_mstatus = 0;
    csr_mie = 0; csr_mip = 0; mtimecmp = 0xFFFFFFFFFFFFFFFF;
    csr_mtval = 0; csr_medeleg = 0; csr_mideleg = 0;
    csr_mcountinhibit = 0; csr_satp = 0;
    lr_valid = false; lr_addr = 0;

    if (CORE_DEBUG)
        std::cout << "[INIT] PC=0x" << std::hex << (unsigned)pc
                  << " SP=0x" << (unsigned)regfile[2] << std::dec << "\n";
}

// ------------------------------------------------------------
// Immediate extractors
// ------------------------------------------------------------
static ap_int<32> sextI(ap_uint<32> insn) {
    #pragma HLS INLINE
    return (ap_int<32>)(ap_int<12>)(insn >> 20);
}
static ap_int<32> sextS(ap_uint<32> insn) {
    #pragma HLS INLINE
    ap_uint<12> u = ((ap_uint<12>)insn.range(31,25) << 5) | (ap_uint<12>)insn.range(11,7);
    return (ap_int<32>)(ap_int<12>)u;
}
static ap_int<32> sextB(ap_uint<32> insn) {
    #pragma HLS INLINE
    ap_uint<13> imm;
    imm[12]         = insn[31];
    imm[11]         = insn[7];
    imm.range(10,5) = insn.range(30,25);
    imm.range(4,1)  = insn.range(11,8);
    imm[0]          = 0;
    return (ap_int<32>)(ap_int<13>)imm;
}
static ap_int<32> sextJ(ap_uint<32> insn) {
    #pragma HLS INLINE
    ap_uint<21> u = ((ap_uint<21>)insn[31]          << 20) |
                    ((ap_uint<21>)insn.range(30,21)  << 1 ) |
                    ((ap_uint<21>)insn[20]           << 11) |
                    ((ap_uint<21>)insn.range(19,12)  << 12);
    return (ap_int<32>)(ap_int<21>)u;
}

// ------------------------------------------------------------
// CSR read / write
// ------------------------------------------------------------
static ap_uint<32> csr_read(unsigned addr) {
    #pragma HLS INLINE
    switch (addr) {
        case 0xF11: case 0xF12: case 0xF13: case 0xF14: return 0;
        case 0x301: return 0x40001101;                       // misa: RV32IMA
        case 0x300: return csr_mstatus;
        case 0x302: return csr_medeleg;
        case 0x303: return csr_mideleg;
        case 0x304: return csr_mie;
        case 0x305: return csr_mtvec;
        case 0x320: return csr_mcountinhibit;
        case 0x340: return csr_mscratch;
        case 0x341: return csr_mepc;
        case 0x342: return csr_mcause;
        case 0x343: return csr_mtval;
        case 0x344: return csr_mip;
        case 0xB00: case 0xC00: return (ap_uint<32>)csr_mcycle;
        case 0xB80: case 0xC80: return (ap_uint<32>)(csr_mcycle >> 32);
        case 0xB02: case 0xC02: return (ap_uint<32>)csr_minstret;
        case 0xB82: case 0xC82: return (ap_uint<32>)(csr_minstret >> 32);
        case 0x180: return csr_satp;
        default:    return 0;
    }
}
static void csr_write(unsigned addr, ap_uint<32> val) {
    #pragma HLS INLINE
    switch (addr) {
        case 0x300: csr_mstatus = val; break;
        case 0x302: csr_medeleg = val; break;
        case 0x303: csr_mideleg = val; break;
        case 0x304: csr_mie = val; break;
        case 0x305: csr_mtvec = val; break;
        case 0x320: csr_mcountinhibit = val; break;
        case 0x340: csr_mscratch = val; break;
        case 0x341: csr_mepc = val; break;
        case 0x342: csr_mcause = val; break;
        case 0x343: csr_mtval = val; break;
        case 0x344: csr_mip = val; break;
        case 0x180: csr_satp = val; break;
        default: break;
    }
}

// ============================================================================
// step_one_instruction
// ----------------------------------------------------------------------------
// The entire algorithm, start to end, for a single instruction. It reads and
// writes architectural state directly. There is no pipeline, no forwarding,
// and no hazard handling: the next instruction does not begin until this one
// has fully retired (writeback + pc update), so those concerns do not exist at
// this level of description. HLS is responsible for overlapping the work of
// successive calls when the enclosing loop is pipelined.
//
// Returns true when the core should stop (sim exit / trap-exit request).
// ============================================================================
static bool step_one_instruction(volatile uint32_t* imem, volatile uint32_t* dmem) {
    #pragma HLS INLINE

    // ---------------- FETCH ----------------
    ap_uint<32> cur_pc  = pc;
    unsigned    im_idx  = addr_to_idx((unsigned)cur_pc);
    #ifdef __SYNTHESIS__
        ap_uint<32> instr = (ap_uint<32>)imem[im_idx];
    #else
        ap_uint<32> instr = (im_idx < RAM_SIZE) ? (ap_uint<32>)imem[im_idx] : (ap_uint<32>)0;
    #endif
    ap_uint<32> next_pc = cur_pc + 4;          // sequential default

    if (CORE_DEBUG)
        std::cout << "\n[FETCH] PC=0x" << std::hex << (unsigned)cur_pc
                  << " Instr=0x" << (unsigned)instr << std::dec << "\n";

    // ---------------- DECODE ----------------
    ap_uint<7> opcode = instr.range(6, 0);
    ap_uint<5> rd     = instr.range(11, 7);
    ap_uint<3> funct3 = instr.range(14, 12);
    ap_uint<5> rs1    = instr.range(19, 15);
    ap_uint<5> rs2    = instr.range(24, 20);
    ap_uint<7> funct7 = instr.range(31, 25);

    ap_int<32> imm;
    switch ((unsigned)opcode) {
        case 0x23: imm = sextS(instr); break;   // Store
        case 0x63: imm = sextB(instr); break;   // Branch
        case 0x6F: imm = sextJ(instr); break;   // JAL
        case 0x2F: imm = 0;            break;    // Atomics
        default:   imm = sextI(instr); break;
    }

    ap_int<32> rs1_val = (rs1 == 0) ? (ap_int<32>)0 : regfile[rs1];
    ap_int<32> rs2_val = (rs2 == 0) ? (ap_int<32>)0 : regfile[rs2];

    // ---------------- EXECUTE ----------------
    // Working results for this instruction. Defaults describe a NOP.
    ap_int<32> alu_result = 0;
    ap_int<32> store_val  = rs2_val;
    bool reg_write = false;
    bool mem_read  = false;
    bool mem_write = false;
    bool is_atomic = false;
    ap_uint<5> atomic_op = 0;
    bool is_trap   = false;
    ap_uint<32> trap_cause = 0;
    ap_uint<32> trap_tval  = 0;
    bool finished  = false;

    switch ((unsigned)opcode) {

    case 0x2F: { // A-extension
        if (ENABLE_A_EXTENSION && funct3 == 0x2) {
            is_atomic  = true;
            atomic_op  = funct7.range(6, 2);
            alu_result = rs1_val;      // effective address
            store_val  = rs2_val;
            reg_write  = true;
        } else {
            is_trap = true; trap_cause = 2;
        }
        break;
    }

    case 0x33: { // R-type
        ap_uint<5> shamt = rs2_val.range(4, 0);
        reg_write = true;
        switch ((unsigned)funct7) {
            case 0x00:
                switch ((unsigned)funct3) {
                    case 0x0: alu_result = rs1_val + rs2_val; break;                              // ADD
                    case 0x1: alu_result = rs1_val << shamt;  break;                              // SLL
                    case 0x2: alu_result = (rs1_val < rs2_val) ? 1 : 0; break;                    // SLT
                    case 0x3: alu_result = ((ap_uint<32>)rs1_val < (ap_uint<32>)rs2_val)?1:0; break; // SLTU
                    case 0x4: alu_result = rs1_val ^ rs2_val; break;                              // XOR
                    case 0x5: alu_result = (ap_uint<32>)rs1_val >> shamt; break;                  // SRL
                    case 0x6: alu_result = rs1_val | rs2_val; break;                              // OR
                    case 0x7: alu_result = rs1_val & rs2_val; break;                              // AND
                    default:  reg_write = false; is_trap = true; trap_cause = 2; break;
                }
                break;
            case 0x20:
                switch ((unsigned)funct3) {
                    case 0x0: alu_result = rs1_val - rs2_val; break;                              // SUB
                    case 0x5: alu_result = rs1_val >> shamt;  break;                              // SRA
                    default:  reg_write = false; is_trap = true; trap_cause = 2; break;
                }
                break;
            case 0x01: // M-extension
                if (ENABLE_M_EXTENSION) {
                    bool is_div  = (funct3 == 0x4), is_divu = (funct3 == 0x5);
                    bool is_rem  = (funct3 == 0x6), is_remu = (funct3 == 0x7);
                    bool is_div_op = is_div || is_divu || is_rem || is_remu;
                    bool is_signed = is_div || is_rem;
                    bool sa = rs1_val[31], sb = rs2_val[31];
                    ap_uint<32> ua = (is_signed && sa) ? (ap_uint<32>)(-rs1_val) : (ap_uint<32>)rs1_val;
                    ap_uint<32> ub = (is_signed && sb) ? (ap_uint<32>)(-rs2_val) : (ap_uint<32>)rs2_val;
                    ap_uint<32> uq = 0, ur = 0;
                    if (is_div_op) {
                        if (ub != 0) { uq = ua / ub; ur = ua - uq * ub; }
                        else         { uq = (ap_uint<32>)-1; ur = ua; }
                    }
                    ap_int<32> rdiv = 0, rrem = 0;
                    if (is_signed) {
                        rdiv = ((sa ^ sb) && ub != 0) ? (ap_int<32>)-uq : (ap_int<32>)uq;
                        rrem = (sa && ub != 0) ? (ap_int<32>)-ur : (ap_int<32>)ur;
                        if (ub == 1 && sb && !sa && rs1_val == (ap_int<32>)0x80000000) { rdiv = rs1_val; rrem = 0; }
                    } else {
                        rdiv = (ap_int<32>)uq; rrem = (ap_int<32>)ur;
                    }
                    switch ((unsigned)funct3) {
                        case 0x0: alu_result = rs1_val * rs2_val; break;
                        case 0x1: alu_result = (ap_int<32>)(((ap_int<64>)rs1_val * (ap_int<64>)rs2_val) >> 32); break;
                        case 0x2: alu_result = (ap_int<32>)(((ap_int<64>)rs1_val * (ap_uint<64>)((ap_uint<32>)rs2_val)) >> 32); break;
                        case 0x3: alu_result = (ap_int<32>)(((ap_uint<64>)((ap_uint<32>)rs1_val) * (ap_uint<64>)((ap_uint<32>)rs2_val)) >> 32); break;
                        case 0x4: case 0x5: alu_result = rdiv; break;
                        case 0x6: case 0x7: alu_result = rrem; break;
                    }
                } else {
                    reg_write = false; is_trap = true; trap_cause = 2;
                }
                break;
            default: reg_write = false; is_trap = true; trap_cause = 2; break;
        }
        break;
    }

    case 0x13: { // I-type ALU
        reg_write = !(rd == 0 && rs1 == 0 && imm == 0);   // NOP writes nothing
        ap_uint<5> shamt = imm.range(4, 0);
        switch ((unsigned)funct3) {
            case 0x0: alu_result = rs1_val + imm; break;                                       // ADDI
            case 0x1: alu_result = rs1_val << shamt; break;                                    // SLLI
            case 0x2: alu_result = (rs1_val < imm) ? 1 : 0; break;                             // SLTI
            case 0x3: alu_result = ((ap_uint<32>)rs1_val < (ap_uint<32>)imm) ? 1 : 0; break;   // SLTIU
            case 0x4: alu_result = rs1_val ^ imm; break;                                       // XORI
            case 0x5:
                if (instr[30] == 0) alu_result = (ap_uint<32>)rs1_val >> shamt;                // SRLI
                else                alu_result = rs1_val >> shamt;                             // SRAI
                break;
            case 0x6: alu_result = rs1_val | imm; break;                                       // ORI
            case 0x7: alu_result = rs1_val & imm; break;                                       // ANDI
            default:  reg_write = false; is_trap = true; trap_cause = 2; break;
        }
        break;
    }

    case 0x03: { // Load
        ap_int<32> addr = rs1_val + imm;
        unsigned align = 0;
        if (funct3 == 0x2)                        align = 0x3;   // LW
        else if (funct3 == 0x1 || funct3 == 0x5)  align = 0x1;   // LH/LHU
        if (((unsigned)addr & align) != 0) {
            is_trap = true; trap_cause = 4; trap_tval = (ap_uint<32>)addr;
        } else {
            alu_result = addr; mem_read = true; reg_write = true;
        }
        break;
    }

    case 0x23: { // Store
        ap_int<32> addr = rs1_val + imm;
        unsigned align = 0;
        if (funct3 == 0x2)      align = 0x3;   // SW
        else if (funct3 == 0x1) align = 0x1;   // SH
        if (((unsigned)addr & align) != 0) {
            is_trap = true; trap_cause = 6; trap_tval = (ap_uint<32>)addr;
        } else {
            alu_result = addr; mem_write = true;
        }
        break;
    }

    case 0x63: { // Branch -- resolved right here, in the algorithm
        bool taken = false;
        switch ((unsigned)funct3) {
            case 0x0: taken = (rs1_val == rs2_val); break;                                   // BEQ
            case 0x1: taken = (rs1_val != rs2_val); break;                                   // BNE
            case 0x4: taken = (rs1_val <  rs2_val); break;                                   // BLT
            case 0x5: taken = (rs1_val >= rs2_val); break;                                   // BGE
            case 0x6: taken = ((ap_uint<32>)rs1_val <  (ap_uint<32>)rs2_val); break;         // BLTU
            case 0x7: taken = ((ap_uint<32>)rs1_val >= (ap_uint<32>)rs2_val); break;         // BGEU
            default:  is_trap = true; trap_cause = 2; break;
        }
        if (taken) next_pc = (ap_uint<32>)((ap_int<32>)cur_pc + imm);
        break;
    }

    case 0x6F: { // JAL
        alu_result = (ap_int<32>)(cur_pc + 4);
        reg_write  = (rd != 0);
        next_pc    = (ap_uint<32>)((ap_int<32>)cur_pc + imm);
        break;
    }

    case 0x67: { // JALR
        alu_result = (ap_int<32>)(cur_pc + 4);
        reg_write  = (rd != 0);
        next_pc    = (ap_uint<32>)(((ap_int<32>)rs1_val + imm) & ~1);
        break;
    }

    case 0x37: { // LUI
        alu_result = (ap_int<32>)(instr & 0xFFFFF000);
        reg_write  = (rd != 0);
        break;
    }

    case 0x17: { // AUIPC
        alu_result = (ap_int<32>)cur_pc + (ap_int<32>)(instr & 0xFFFFF000);
        reg_write  = (rd != 0);
        break;
    }

    case 0x0F: // FENCE / FENCE.I -- no architectural effect here
        break;

    case 0x73: { // SYSTEM
        unsigned   csr_addr = imm.range(11, 0);
        ap_uint<5> rs1_imm  = rs1;
        ap_uint<32> cur_csr = csr_read(csr_addr);
        switch ((unsigned)funct3) {
            case 0x0: // ECALL / EBREAK / WFI / MRET
                if (imm == 0x000) {
                    #ifndef __SYNTHESIS__
                    if (regfile[17] == 93) {
                        finished = true;
                        std::cout << "[CORE] ECALL exit (a7==93).\n";
                    }
                    #endif
                    is_trap = true; trap_cause = 11;                 // ECALL from M
                } else if (imm == 0x001) {
                    is_trap = true; trap_cause = 3;                  // EBREAK
                } else if (imm == 0x302) {                           // MRET
                    next_pc = (ap_uint<32>)csr_mepc;
                    bool mpie = (csr_mstatus >> 7) & 1;
                    if (mpie) csr_mstatus |= (1 << 3); else csr_mstatus &= ~(1 << 3);
                    csr_mstatus |= (1 << 7);
                }
                // WFI (0x105): treated as a NOP here.
                break;
            case 0x1: alu_result = cur_csr; reg_write = (rd != 0);
                      csr_write(csr_addr, (ap_uint<32>)rs1_val); break;                       // CSRRW
            case 0x2: alu_result = cur_csr; reg_write = (rd != 0);
                      if (rs1 != 0) csr_write(csr_addr, cur_csr | (ap_uint<32>)rs1_val); break; // CSRRS
            case 0x3: alu_result = cur_csr; reg_write = (rd != 0);
                      if (rs1 != 0) csr_write(csr_addr, cur_csr & ~(ap_uint<32>)rs1_val); break; // CSRRC
            case 0x5: alu_result = cur_csr; reg_write = (rd != 0);
                      csr_write(csr_addr, (ap_uint<32>)rs1_imm); break;                        // CSRRWI
            case 0x6: alu_result = cur_csr; reg_write = (rd != 0);
                      if (rs1_imm != 0) csr_write(csr_addr, cur_csr | (ap_uint<32>)rs1_imm); break; // CSRRSI
            case 0x7: alu_result = cur_csr; reg_write = (rd != 0);
                      if (rs1_imm != 0) csr_write(csr_addr, cur_csr & ~(ap_uint<32>)rs1_imm); break; // CSRRCI
            default:  is_trap = true; trap_cause = 2; break;
        }
        break;
    }

    default:
        is_trap = true; trap_cause = 2;   // illegal instruction
        break;
    }

    // ---------------- MEMORY ----------------
    // Suppress side effects on a trap.
    if (is_trap) { mem_read = false; mem_write = false; reg_write = false; is_atomic = false; }

    unsigned ea       = (unsigned)alu_result;
    unsigned d_idx    = addr_to_idx(ea);
    unsigned byte_off = ea & 0x3;

    bool ram_oob = false;
    #ifndef __SYNTHESIS__
    ram_oob = (d_idx >= RAM_SIZE);   // sim-only guard; index is in-range by construction in HW
    #endif

    if (is_atomic && !ram_oob) {
        uint32_t   raw    = dmem[d_idx];
        ap_int<32> loaded = (ap_int<32>)raw;
        ap_int<32> wval   = 0;
        bool do_write = false;

        if (atomic_op == 0x02) {                 // LR.W
            lr_addr = ea; lr_valid = true; alu_result = loaded;
        } else if (atomic_op == 0x03) {          // SC.W
            if (lr_valid && lr_addr == ea) { wval = store_val; do_write = true; alu_result = 0; lr_valid = false; }
            else                           { alu_result = 1; }
        } else {                                 // AMO r-m-w
            ap_int<32> b = store_val; do_write = true;
            switch ((unsigned)atomic_op) {
                case 0x01: wval = b; break;                                                   // AMOSWAP
                case 0x00: wval = loaded + b; break;                                          // AMOADD
                case 0x04: wval = loaded ^ b; break;                                          // AMOXOR
                case 0x0C: wval = loaded & b; break;                                          // AMOAND
                case 0x08: wval = loaded | b; break;                                          // AMOOR
                case 0x10: wval = (loaded < b) ? loaded : b; break;                           // AMOMIN
                case 0x14: wval = (loaded > b) ? loaded : b; break;                           // AMOMAX
                case 0x18: wval = ((ap_uint<32>)loaded < (ap_uint<32>)b) ? loaded : b; break; // AMOMINU
                case 0x1C: wval = ((ap_uint<32>)loaded > (ap_uint<32>)b) ? loaded : b; break; // AMOMAXU
                default:   do_write = false; break;
            }
            alu_result = loaded;
        }
        if (do_write) { dmem[d_idx] = (uint32_t)wval; lr_valid = false; }
    }
    else if (mem_read) {
        // MMIO: UART status
        if ((ea & 0xFFFFF000) == 0x10000000) {
            #ifdef __SYNTHESIS__
                alu_result = (ap_int<32>)dmem[d_idx];
            #else
                alu_result = 0x60;   // always TX-ready in sim
            #endif
        }
        // MMIO: CLINT mtimecmp / mtime
        else if (ea == 0x02004000) { alu_result = (ap_int<32>)(mtimecmp & 0xFFFFFFFF); }
        else if (ea == 0x02004004) { alu_result = (ap_int<32>)(mtimecmp >> 32); }
        else if (ea == 0x0200BFF8) { alu_result = (ap_int<32>)(csr_mcycle & 0xFFFFFFFF); }
        else if (ea == 0x0200BFFC) { alu_result = (ap_int<32>)(ap_uint<32>)(csr_mcycle >> 32); }
        else if (ram_oob) { alu_result = 0; }
        else {
            ap_uint<32> word = (ap_uint<32>)dmem[d_idx];
            ap_uint<32> raw  = word >> (byte_off * 8);
            switch ((unsigned)funct3) {
                case 0: alu_result = (ap_int<32>)(ap_int<8>)raw.range(7, 0); break;            // LB
                case 1: alu_result = (ap_int<32>)(ap_int<16>)raw.range(15, 0); break;          // LH
                case 2: alu_result = (ap_int<32>)raw; break;                                   // LW
                case 4: alu_result = (ap_int<32>)(ap_uint<32>)raw.range(7, 0); break;          // LBU
                case 5: alu_result = (ap_int<32>)(ap_uint<32>)raw.range(15, 0); break;         // LHU
                default: reg_write = false; break;
            }
        }
    }
    else if (mem_write) {
        lr_valid = false;   // any store breaks a reservation

        if ((ea & 0xFFFFF000) == 0x10000000) {                 // UART
            #ifdef __SYNTHESIS__
                dmem[d_idx] = (uint32_t)(ap_uint<32>)store_val;
            #else
                if ((ea & 0xFF) == 0x00) { std::cout << (char)(store_val & 0xFF) << std::flush; }
            #endif
        }
        else if (ea == 0x02004000) { mtimecmp = (mtimecmp & 0xFFFFFFFF00000000) | (ap_uint<32>)store_val; }
        else if (ea == 0x02004004) { mtimecmp = (mtimecmp & 0x00000000FFFFFFFF) | ((ap_uint<64>)store_val << 32); }
        else if (!ram_oob) {
            ap_uint<32> word = (ap_uint<32>)dmem[d_idx];
            ap_uint<32> sv   = (ap_uint<32>)store_val;
            ap_uint<32> mask = 0;
            switch ((unsigned)funct3) {
                case 0: mask = (ap_uint<32>)0xFF   << (byte_off * 8); break; // SB
                case 1: mask = (ap_uint<32>)0xFFFF << (byte_off * 8); break; // SH
                case 2: mask = 0xFFFFFFFF; break;                            // SW
            }
            word = (word & ~mask) | ((sv << (byte_off * 8)) & mask);
            dmem[d_idx] = (uint32_t)word;

#if ENABLE_TOHOST_EXIT
            if (ea == 0x80001000 && (sv & 1) != 0) {
                is_finished = true;
                if (CORE_DEBUG)
                    std::cout << "[TOHOST] completion 0x" << std::hex << (unsigned)sv << std::dec << "\n";
            }
#endif
#if ENABLE_HTIF_EMULATION
            if (ea == 0x80001000 && (sv & 1) == 0) {
                dmem[addr_to_idx(0x80001040)] = 1;   // ack via fromhost
            }
#endif
        }
    }

    // ---------------- TRAP redirect ----------------
    if (is_trap) {
        csr_mepc   = cur_pc;
        csr_mcause = trap_cause;
        csr_mtval  = trap_tval;
        next_pc    = csr_mtvec;
    }

    // ---------------- WRITEBACK ----------------
    if (reg_write && rd != 0) {
        regfile[rd] = alu_result;
        if (CORE_DEBUG)
            std::cout << "[WB] x" << (int)rd << " <= 0x" << std::hex
                      << (int)alu_result << std::dec << "\n";
    }
    regfile[0] = 0;

    // ---------------- COMMIT PC ----------------
    pc = next_pc;

#if EXIT_ON_TRAP
    if (is_trap) finished = true;
#endif
    return finished;
}

// ============================================================================
// Top-level: run the algorithm in a loop and let HLS pipeline it.
// Signature/pragmas kept identical to onchip_core.cpp for a drop-in swap.
// ============================================================================
void riscv_step(volatile uint32_t* imem, volatile uint32_t* dmem,
                int max_cycles, int* cycles_output, int* instret_output,
                ap_uint<32> entry_pc, ap_uint<32> dtb_addr, ap_uint<1> start) {
    #pragma HLS INTERFACE ap_memory port=imem depth=RAM_SIZE
    #pragma HLS INTERFACE ap_memory port=dmem depth=RAM_SIZE
    #pragma HLS INTERFACE s_axilite port=max_cycles    bundle=control
    #pragma HLS INTERFACE s_axilite port=cycles_output bundle=control
    // Instructions retired, exposed as a port. Globals live inside the RTL and
    // are not written back to the C testbench, so reading csr_minstret directly
    // gives 0 under co-simulation and over JTAG; only interface outputs cross
    // that boundary. Needed for cycles-per-instruction, which is the only
    // figure comparable across the three cores -- their loop iterations mean
    // different things (here one iteration is one retired *instruction*, in the
    // pipelined core it is one modeled *cycle*).
    #pragma HLS INTERFACE s_axilite port=instret_output bundle=control
    #pragma HLS INTERFACE s_axilite port=entry_pc      bundle=control
    #pragma HLS INTERFACE s_axilite port=dtb_addr      bundle=control
    #pragma HLS INTERFACE s_axilite port=return        bundle=control
    #pragma HLS INTERFACE ap_none   port=start
    // Register file implementation must match the pipelined core's, or the
    // comparison between the two modeling styles is confounded by storage
    // choice rather than measuring the styles themselves. Fully partitioned
    // flip-flops rather than a 2-port LUTRAM: measured 2026-08-27, this alone
    // moves INSTRUCTION_LOOP from II=7 to II=4, so it is not a neutral detail.
    #pragma HLS ARRAY_PARTITION variable=regfile type=complete dim=1

    WAIT_FOR_START: while (!start) {
        #pragma HLS PIPELINE II=1
    }

    #ifdef __SYNTHESIS__
        pc = entry_pc;
        for (int i = 0; i < 32; i++) regfile[i] = 0;
        regfile[2]  = (ap_uint<32>)DMEM_STACK_TOP;   // top of the on-chip BRAM window
        regfile[10] = 0;
        regfile[11] = dtb_addr;
        csr_mcycle = 0; csr_minstret = 0; csr_mstatus = 0;
        csr_mtvec = 0; csr_mepc = 0; csr_mcause = 0; csr_mscratch = 0;
        csr_mie = 0; csr_mip = 0; mtimecmp = 0xFFFFFFFFFFFFFFFF;
        csr_mtval = 0; csr_medeleg = 0; csr_mideleg = 0;
        csr_mcountinhibit = 0; csr_satp = 0;
        lr_valid = false; lr_addr = 0;
    #endif

    is_finished = false;

    // The whole processor: one call = one fully-retired instruction.
    // `#pragma HLS PIPELINE` asks HLS to overlap successive instructions; the
    // tool discovers the II from the pc/regfile/memory recurrences instead of
    // us hand-wiring a pipeline.
    INSTRUCTION_LOOP: while (true) {
        #pragma HLS LOOP_TRIPCOUNT min=50 max=500000
        #pragma HLS PIPELINE
        csr_mcycle++;

        bool finished = step_one_instruction(imem, dmem);
        csr_minstret++;

        if (is_finished || finished ||
            (max_cycles > 0 && (int)(ap_uint<32>)csr_mcycle >= max_cycles)) {
            *cycles_output  = (int)(ap_uint<32>)csr_mcycle;
            *instret_output = (int)(ap_uint<32>)csr_minstret;
            return;
        }
    }
}
