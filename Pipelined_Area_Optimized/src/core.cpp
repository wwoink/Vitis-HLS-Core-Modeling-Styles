// ============================================================================
// core_v2 -- parameterized 5-stage RV32 core for Vitis HLS
// ============================================================================
//
// Restructured from ii1/pipelined_core_bytelane.cpp (GOLDEN; do not edit it).
// Phase 1: structure only, zero behavioural change in the default
// configuration. See BRIEF.md for the contract and NOTES.md for what moved
// where and what is uncertain.
//
// BUILD MODEL -- READ THIS BEFORE ADDING FILES
//
// This is the ONLY translation unit. Every core_v2/*.h below is a *section* of
// this file, not an independent module: they define globals and non-inline
// functions and are meant to be included exactly once, here, in this order.
// Splitting the core across translation units would (a) break the single
// definition of the architectural state and (b) stop Vitis from inlining the
// stages into the loop body, which is what the II=1 schedule depends on
// (BRIEF constraint 2). If you need a second .cpp, don't.
//
// The synthesis config points at this file alone:
//     syn.top=riscv_step
//     syn.file=<...>/core_v2/core.cpp
//     syn.cflags=-I <...>/ii1/include        (for core.h: RAM_SIZE etc.)
// Configuration overrides go in syn.cflags too, e.g. -DCFG_ENABLE_A_EXT=1.
//
// Section map (golden line ranges in each header):
//   config.h          compile-time switches                      (golden 16-36)
//   isa.h             opcode / mcause names                       (new)
//   core_types.h      stage-output and pipeline-register structs  (38-83, 1112-1160)
//   core_state.h      global architectural state, CORE_DEBUG      (7-14, 114-164)
//   memmap.h          MMIO addresses, addr_to_idx                 (85-112)
//   csr.h             csr_read / csr_write                        (250-313)
//   stage_fetch.h     fetch                                       (315-344)
//   stage_decode.h    immediates, decode                          (211-248, 346-380)
//   stage_execute.h   execute, split by opcode class              (382-742)
//   stage_memory.h    byte-lane dmem, memory, split by arm        (744-1098)
//   control.h         forwarding, ID redirect, hazards            (1162-1277, 1372-1523)
//   branch_policy.h   next-PC policy (phase-2 seam)               (new)
//   this file         riscv_init, writeback, stage wrappers,      (166-209, 1100-1110,
//                     riscv_step                                   1279-1370, 1525-1756)

#include <ap_int.h>
#include <iostream>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include "core.h"          // ii1/include: RAM_SIZE, DRAM_BASE, DMEM_STACK_TOP, externs

#include "config.h"
#include "isa.h"
#include "core_types.h"
#include "core_state.h"    // defines the globals; include ONCE
#include "memmap.h"
#include "csr.h"
#include "stage_fetch.h"
#include "stage_decode.h"
#include "stage_execute.h"
#include "stage_memory.h"
#include "control.h"
#include "branch_policy.h"

// ------------------------------------------------------------
// Initialization Function (C-simulation reset path)
// ------------------------------------------------------------
// Verbatim from golden 169-209. Note this differs from the synthesis-time
// reset block inside riscv_step() (sp, a1, x1 = 0xDEADBEEF, and the trap CSRs
// are not touched here). Both are preserved as-is; see NOTES.md.
void riscv_init() {
    pc = ENTRY_PC;
    for(int i=0; i<32; i++) regfile[i] = 0;
#if CFG_REGFILE_RAM
    for(int i=0; i<32; i++) regfile2[i] = 0;
#endif

    regfile[1] = (ap_int<32>)0xDEADBEEF;
    regfile[0] = 0;
    regfile[2] = (ap_int<32>) (unsigned)DMEM_STACK_TOP;

    //Linux setup
    regfile[10] = 0;         // a0 = Hart ID (0)
    regfile[11] = 0x80800000; // a1 = Device Tree Address
#if CFG_REGFILE_RAM
    regfile2[1] = regfile[1]; regfile2[2] = regfile[2];
    regfile2[10] = regfile[10]; regfile2[11] = regfile[11];
#endif

    if(CORE_DEBUG) {
        std::cout << "[INIT] Core Reset. PC=0x" << std::hex << (unsigned)pc
                  << ", SP=0x" << (unsigned)regfile[2] << std::dec << std::endl;
    }

    is_finished = false;

    csr_mcycle = 0;
    csr_minstret = 0;
    csr_mstatus = 0;

    // Reset Timer state
    csr_mie = 0;
    csr_mip = 0;
    mtimecmp = 0xFFFFFFFFFFFFFFFF;

    // Reset Sink CSRs
    csr_mtval = 0;
    csr_medeleg = 0;
    csr_mideleg = 0;
    csr_mcountinhibit = 0;
    csr_satp = 0;

    // Reset Atomic State
    lr_valid = false;
    lr_addr = 0;

    htif_ack_pending = false;
}

// ------------------------------------------------------------
// Stage: Writeback
// ------------------------------------------------------------
void writeback(const MemOut& m) {
    #pragma HLS INLINE
    if (m.reg_write && m.rd != 0 && !m.is_trap) {
        regfile[m.rd] = m.value;
#if CFG_REGFILE_RAM
        regfile2[m.rd] = m.value;
#endif
        if(CORE_DEBUG) std::cout << "[WB] x" << (int)m.rd << " <= 0x" << std::hex << (int)m.value << std::dec << "\n";
    }
#if CFG_REGFILE_RAM
    // No x0 pin-down here. The write above already skips rd == 0 and decode
    // short-circuits reads of x0, so this store only ever wrote the value x0
    // already held -- but against a RAM it is a write every cycle that collides
    // with the read port, and Vitis scheduled II=2 because of it (HLS 200-880,
    // 'store of constant 0 on array regfile' vs the decode load).
#else
    regfile[0] = 0;
#endif
}

// ============================================================
// Pipeline Stage Wrappers
// ============================================================
// Verbatim from golden 1282-1370 (ENABLE_FORWARDING -> CFG_ENABLE_FORWARDING).
// run_fetch_stage / run_decode_stage carried no INLINE pragma in golden and
// carry none here; run_execute_stage / run_memory_stage did and do.
static IFIDReg run_fetch_stage(volatile uint32_t* imem, ap_uint<32> fetch_pc) {
    IFIDReg out = make_ifid_bubble();
    out.valid = true;
    out.data = fetch(imem, fetch_pc);
    return out;
}

static IDEXReg run_decode_stage(const IFIDReg& if_id, const MEMWBReg& mem_wb) {
#if CFG_AREA_CUT_DECODE_ONCE
    // With the class flags, Vitis no longer auto-inlines this function; kept as
    // its own registered instance it turned id_ex.valid into a carried
    // dependence and the loop fell to II=2. Force it inline.
    #pragma HLS INLINE
#endif
    IDEXReg out = make_idex_bubble();
    if (if_id.valid) {
        out.valid = true;
        out.data = decode(if_id.data);

        // WB->ID bypass.
        //
        // writeback() used to run before this stage, so decode() observed the
        // committed register file and picked up the retiring instruction's
        // result implicitly. That statement order is a write-then-read (RAW)
        // dependency on regfile that exists only because C is sequential; it
        // forced writeback into an FSM state of its own ahead of every other
        // stage. Real RTL has no such ordering: ID reads the old register file
        // and a bypass mux supplies the WB result in the same cycle.
        //
        // writeback() now runs after this stage, making the regfile access a
        // read-then-write (WAR), which hardware completes in one cycle. This
        // bypass restores the value decode() would otherwise have missed.
        //
        // Not governed by CFG_ENABLE_FORWARDING (golden: unconditional).
        if (can_forward_from_memwb(mem_wb)) {
            if (out.data.rs1 != 0 && out.data.rs1 == mem_wb.data.rd) {
                out.data.rs1_val = mem_wb.data.value;
            }
            if (out.data.rs2 != 0 && out.data.rs2 == mem_wb.data.rd) {
                out.data.rs2_val = mem_wb.data.value;
            }
        }
    }
    return out;
}

static EXMEMReg run_execute_stage(const IDEXReg& id_ex,
                                  const EXMEMReg& ex_mem,
                                  const MEMWBReg& mem_wb) {
    #pragma HLS INLINE
    EXMEMReg out = make_exmem_bubble();

    if (id_ex.valid) {
        DecodeOut d = id_ex.data;

#if CFG_ENABLE_FORWARDING
        // Forward rs1
        if (d.rs1 != 0) {
            if (can_forward_from_exmem(ex_mem) && d.rs1 == ex_mem.data.rd) {
                d.rs1_val = ex_mem.data.alu_result;
            } else if (can_forward_from_memwb(mem_wb) && d.rs1 == mem_wb.data.rd) {
                d.rs1_val = mem_wb.data.value;
            }
        }

        // Forward rs2
        if (d.rs2 != 0) {
            if (can_forward_from_exmem(ex_mem) && d.rs2 == ex_mem.data.rd) {
                d.rs2_val = ex_mem.data.alu_result;
            } else if (can_forward_from_memwb(mem_wb) && d.rs2 == mem_wb.data.rd) {
                d.rs2_val = mem_wb.data.value;
            }
        }
#endif

        out.valid = true;
        out.data = execute(d);
    }

    return out;
}

static MEMWBReg run_memory_stage(const DMem& dmem, const EXMEMReg& ex_mem) {
    // Dissolve the module boundary. As a separate RTL module this stage had
    // registered inputs and outputs, and its depth of 2 propagated straight
    // into the loop -- with II == D, every cycle of stage depth cost a cycle of
    // initiation interval. Inlining lets the scheduler place the memory logic
    // inside the loop's existing states: II 4 -> 3, and for the first time
    // II (3) < D (4), meaning iterations finally overlap.
    #pragma HLS INLINE
    MEMWBReg out = make_memwb_bubble();
    if (ex_mem.valid) {
        out.valid = true;
        out.data = memory(dmem, ex_mem.data);
    }
    return out;
}

// ------------------------------------------------------------
// Top-Level Step Function
// ------------------------------------------------------------
// Verbatim from golden 1528-1756 except: `pc + 4` -> bp_predict_next_pc(pc)
// (identical arithmetic under CFG_BP_NONE), EXIT_ON_TRAP -> CFG_EXIT_ON_TRAP,
// and the PHASE-2 SEAM comment.
// The data-memory port list depends on CFG_DMEM_IMPL (config.h). Everything
// after the signature/pragma block is common to both backends.
#if CFG_DMEM_IMPL == CFG_DMEM_STROBE
void riscv_step(volatile uint32_t* imem,
                dmem_strobe_word_t* dmem,
                int max_cycles, int* cycles_output, int* instret_output,
                volatile ap_uint<1>* core_active,
                ap_uint<32> entry_pc, ap_uint<32> dtb_addr, ap_uint<1> start) {
#else
void riscv_step(volatile uint32_t* imem,
                volatile uint8_t* dmem_b0, volatile uint8_t* dmem_b1,
                volatile uint8_t* dmem_b2, volatile uint8_t* dmem_b3,
                int max_cycles, int* cycles_output, int* instret_output,
                volatile ap_uint<1>* core_active,
                ap_uint<32> entry_pc, ap_uint<32> dtb_addr, ap_uint<1> start) {
#endif
    // EXPERIMENT: on-chip fixed-latency memory (Comet-style) instead of DRAM.
    // ap_memory gives a BRAM-style port (~1-2 cycle deterministic access), so
    // the pipeline body has no variable m_axi latency -- the thing that forced
    // II=169. No cache is present in this core (direct imem/dmem access).
    #pragma HLS INTERFACE ap_memory port=imem depth=RAM_SIZE
    // EXPERIMENT 2 (tried, no effect -- kept as a documented negative result):
    //   storage_type=ram_t2p left run_memory_stage at latency 2 / II 3 and the
    //   loop at II 5, and Vitis generated no second port. The memory stage's
    //   three states are an ordered chain, not a port conflict: the RMW read
    //   must precede the RMW write, and the second store (HTIF, AMO) cannot be
    //   hoisted above it because d_idx and fromhost_idx are not provably
    //   disjoint. Extra ports relieve resource contention; this is a
    //   dependency, so ports cannot help.
#if CFG_DMEM_IMPL == CFG_DMEM_STROBE
    // One 36-bit port: [31:0] data, [35:32] byte-write strobe (core_types.h,
    // stage_memory.h). A sub-word store is a single write; the strobe rides on
    // the same d0 bus as the data, and the glue routes it to the BRAM's WEA.
    #pragma HLS INTERFACE ap_memory port=dmem depth=RAM_SIZE
#else
    // Four byte-wide ports sharing the word index. Depth is RAM_SIZE words, one
    // byte per word per lane, so total capacity is unchanged.
    #pragma HLS INTERFACE ap_memory port=dmem_b0 depth=RAM_SIZE
    #pragma HLS INTERFACE ap_memory port=dmem_b1 depth=RAM_SIZE
    #pragma HLS INTERFACE ap_memory port=dmem_b2 depth=RAM_SIZE
    #pragma HLS INTERFACE ap_memory port=dmem_b3 depth=RAM_SIZE
#endif
    #pragma HLS INTERFACE s_axilite port=max_cycles bundle=control
    #pragma HLS INTERFACE s_axilite port=cycles_output bundle=control
    // Instructions retired, exposed as a port rather than read from the global
    // csr_minstret. Globals live inside the RTL and are not written back to the
    // C testbench, so in co-simulation the global reads 0; only interface
    // outputs cross that boundary. Cycles must come from the RTL simulation, so
    // the instruction count has to come from the same run to be paired with it.
    #pragma HLS INTERFACE s_axilite port=instret_output bundle=control
    #pragma HLS INTERFACE s_axilite port=entry_pc bundle=control
    #pragma HLS INTERFACE s_axilite port=dtb_addr bundle=control
    #pragma HLS INTERFACE s_axilite port=return bundle=control
    #pragma HLS INTERFACE ap_none port=start
    // 'core_active' is a dedicated output pin, held high for the whole run so an
    // external free-running counter can measure TRUE RTL clock cycles. This is
    // the only way to get a real CoreMark score: cycles_output counts modeled
    // pipeline ticks (1 per INSTRUCTION_LOOP iteration), and C-simulation and
    // co-simulation have no real-cycle reference to fall back on -- the number
    // has to come from hardware. No effect in C-simulation. See
    // hw/cycle_counter.v for the counter that consumes this signal, and
    // hw/README.md for the block-design wiring.
    #pragma HLS INTERFACE ap_none port=core_active
    // Register file as flip-flops instead of a 2-port RAM. A ram_2p has only
    // 1 read + 1 write port, forcing decode's two operand reads (rs1, rs2) and
    // writeback's write to serialize across cycles -- resource contention, not a
    // data dependency. Full partition makes every register its own FF, giving
    // unlimited concurrent reads/writes so those accesses (and thus the stages)
    // can overlap in a single cycle. (BRIEF constraint 4: load-bearing.)
#if CFG_REGFILE_RAM
    // Two mirrored RAMs, one per read port, in LUT-RAM. The read latency of one
    // cycle is absorbed by the ID/EX boundary now that nothing resolves in
    // decode (CFG_RESOLVE_BRANCH_IN_EX).
    #pragma HLS BIND_STORAGE variable=regfile  type=ram_2p impl=lutram
    #pragma HLS BIND_STORAGE variable=regfile2 type=ram_2p impl=lutram
#else
    #pragma HLS ARRAY_PARTITION variable=regfile type=complete dim=1
#endif

    // Idle until the run actually starts; keep the activity pin low so the
    // external counter does not accumulate during the wait.
    *core_active = 0;

    WAIT_FOR_START: while (!start) {
        #pragma HLS PIPELINE II=1
    }

    // Core is now executing -- gate the external cycle counter on.
    *core_active = 1;

    #ifdef __SYNTHESIS__
        pc = entry_pc;
#if !CFG_AREA_CUT_NO_REGFILE_RESET
        for (int i = 0; i < 32; i++) regfile[i] = 0;
        regfile[2]  = entry_pc + 0x3FFFC;   // stack top within the 256 KB on-chip region
        regfile[10] = 0;
        regfile[11] = dtb_addr;
#endif

        csr_mcycle = 0;
        csr_minstret = 0;
        csr_mstatus = 0;
        csr_mtvec = 0;
        csr_mepc = 0;
        csr_mcause = 0;
        csr_mscratch = 0;
        csr_mie = 0;
        csr_mip = 0;
        mtimecmp = 0xFFFFFFFFFFFFFFFF;
        csr_mtval = 0;
        csr_medeleg = 0;
        csr_mideleg = 0;
        csr_mcountinhibit = 0;
        csr_satp = 0;
        lr_valid = false;
        lr_addr = 0;
        htif_ack_pending = false;
    #endif

    is_finished = false;

    // ---------------- Pipeline Registers ----------------
    IFIDReg  if_id  = make_ifid_bubble();
    IDEXReg  id_ex  = make_idex_bubble();
    EXMEMReg ex_mem = make_exmem_bubble();
    MEMWBReg mem_wb = make_memwb_bubble();

    INSTRUCTION_LOOP: while (true) {
        #pragma HLS LOOP_TRIPCOUNT min=50 max=500000
        // With fixed-latency on-chip memory (ap_memory) and no cache-refill
        // sub-loops, the loop body is fixed-latency -- so pipelining should now
        // reach a low II (limited by the pc/regfile recurrences), unlike the
        // DRAM+cache core where the m_axi miss latency forced II=169.
        // (BRIEF constraint 4: load-bearing.)
        #pragma HLS PIPELINE
        // csr_mcycle++ has moved to the end of the body. Incrementing here made
        // every downstream reader of csr_mcycle -- the mtime MMIO in the memory
        // stage and the mcycle/cycle CSRs in execute -- wait on the increment,
        // a write-then-read forced purely by statement order. It cost a whole
        // FSM state (ST_1, delay 1.08ns of a 3.65ns budget). The stages now see
        // the count as of the start of the modeled cycle.

        // =====================================================
        // 1. COMPUTE NEXT PIPELINE REGISTERS FROM OLD ONES
        // =====================================================
        // EXPERIMENT: strip volatile from the data-memory accesses. volatile
        // forces the scheduler to preserve the exact program order of every
        // access, which is the leading explanation for both the read-store-store
        // chain that holds this stage at II=3 and for Vitis refusing to build a
        // second port under storage_type=ram_t2p. The top-level parameter keeps
        // its volatile qualifier so the testbench's extern declaration, shared
        // with onchip_core.cpp, still matches.
#if CFG_DMEM_IMPL == CFG_DMEM_STROBE
        DMemStrobe dmem_h;
        dmem_h.m = dmem;
#else
        DMemLanes dmem_h;
        dmem_h.b0 = const_cast<uint8_t*>(dmem_b0);
        dmem_h.b1 = const_cast<uint8_t*>(dmem_b1);
        dmem_h.b2 = const_cast<uint8_t*>(dmem_b2);
        dmem_h.b3 = const_cast<uint8_t*>(dmem_b3);
#endif
#if CFG_AREA_CUT_TRAP_TARGET_FLAG
        // Trap/MRET target for a redirect taken this iteration, read before
        // execute runs so it is last iteration's CSR state (execute is gated
        // off in that case anyway -- CFG_FIX_TRAP_WRONG_PATH).
        ap_uint<32> trap_target = ex_mem.data.is_mret ? (ap_uint<32>)csr_mepc : (ap_uint<32>)csr_mtvec;
#endif
        MEMWBReg next_mem_wb = run_memory_stage(dmem_h, ex_mem);
#if CFG_FIX_TRAP_WRONG_PATH
        // A trap/MRET redirects from the registered EX/MEM, one cycle late, so
        // the instruction now in ID/EX is on the wrong path. Execute must not
        // see it: squashing its result afterwards is not enough, because
        // execute() writes CSRs (and trap state) directly. Without this the
        // instruction commits -- tests/trapchk: an ECALL's successor runs twice,
        // an MRET's successor runs once, a wrong-path CSR write sticks.
        IDEXReg id_ex_exec = id_ex;
        if (ex_mem.valid && ex_mem.data.branch_taken) id_ex_exec.valid = false;
        EXMEMReg next_ex_mem = run_execute_stage(id_ex_exec, ex_mem, mem_wb);
#else
        EXMEMReg next_ex_mem = run_execute_stage(id_ex, ex_mem, mem_wb);
#endif
        IDEXReg  next_id_ex  = run_decode_stage(if_id, mem_wb);
        IFIDReg  next_if_id  = run_fetch_stage(imem, pc);

        // =====================================================
        // 2. WRITEBACK: commit oldest instruction
        // =====================================================
        // Deliberately placed after the stages above. When this ran first it
        // owned an FSM state by itself, because decode() read the register file
        // it writes. With the WB->ID bypass in run_decode_stage() the ordering
        // is now read-then-write, which costs no extra state.
        if (mem_wb.valid) {
#if CFG_TRACE_RETIRE && !defined(__SYNTHESIS__)
            printf("R %08x\n", (unsigned)mem_wb.data.dbg_pc);
#endif
            writeback(mem_wb.data);
            csr_minstret++;
        }

        // Default next PC (policy: branch_policy.h; CFG_BP_NONE -> pc + 4)
        ap_uint<32> next_pc = bp_predict_next_pc(pc);

        // =====================================================
        // 2.5 Check for hazard
        // =====================================================
        bool stall = decode_has_hazard(if_id, id_ex, ex_mem);

        if (stall) {
            next_pc  = pc;                    // hold PC
            next_if_id = if_id;               // hold fetched instruction
            next_id_ex = make_idex_bubble();  // bubble into EX
        }

        // =====================================================
        // 3. NEXT-PC LOGIC
        //    Branch/JAL/JALR redirects are now resolved from ID.
        //    Trap/MRET redirects still come from EX.
        // =====================================================
        // PHASE-2 SEAM: a branch predictor is trained here, where the resolved
        // outcome (id_redirect) is known, and the redirect becomes conditional
        // on the prediction having been wrong. Under CFG_BP_NONE nothing is
        // predicted, so every resolved transfer redirects.
#if CFG_RESOLVE_BRANCH_IN_EX
        // Resolved in EX, taken combinationally from the result computed this
        // iteration. Two fetched instructions die instead of one: the one in
        // IF/ID and the one decode just produced. A redirect outranks a stall --
        // the stalled instruction is on the wrong path.
        if (next_ex_mem.valid && next_ex_mem.data.br_redirect) {
            next_pc    = next_ex_mem.data.br_target;
            next_if_id = make_ifid_bubble();
            next_id_ex = make_idex_bubble();
        }
#else
        if (!stall) {
            IDRedirect id_redirect = compute_id_redirect(next_id_ex, ex_mem, mem_wb);

            if (id_redirect.valid) {
                next_pc = id_redirect.next_pc;

                // Kill the sequential instruction fetched after the control
                // instruction. The control instruction itself remains in ID/EX
                // so JAL/JALR can still write rd = PC + 4.
                next_if_id = make_ifid_bubble();
            }
        }
#endif

        // Older EX-stage redirects, such as traps and MRET, have priority over
        // any younger ID-stage redirect.
        // Older EX-stage redirects (traps, MRET) taken from the REGISTERED
        // ex_mem rather than the freshly computed next_ex_mem. Reading
        // next_ex_mem put execute() -> branch_taken -> next_pc -> pc inside the
        // loop-carried path, which is one of the recurrences holding II at 2.
        // Reading the registered copy costs one extra cycle of redirect latency
        // on traps and MRET -- both rare -- and takes execute() off this path.
        if (ex_mem.valid && ex_mem.data.branch_taken) {
#if CFG_AREA_CUT_TRAP_TARGET_FLAG
            next_pc = trap_target;
#else
            next_pc = ex_mem.data.next_pc;
#endif
            next_if_id = make_ifid_bubble();
            next_id_ex = make_idex_bubble();
            next_ex_mem.data.branch_taken = false;
        }

        // =====================================================
        // 4. COMMIT PIPELINE REGISTERS
        // =====================================================
        mem_wb = next_mem_wb;
        ex_mem = next_ex_mem;
        id_ex  = next_id_ex;
        if_id  = next_if_id;

        pc = next_pc;

        // Advance the cycle counter last, so it does not serialize ahead of the
        // stages that read it. Placed before the exit check below so the
        // max_cycles bound still counts this iteration.
        csr_mcycle++;

        // =====================================================
        // 5. EXIT CHECK
        // =====================================================
#if CFG_EXIT_ON_TRAP
        bool trap_exit = mem_wb.valid && mem_wb.data.is_trap;
#else
        bool trap_exit = false;
#endif

        if (is_finished ||
            trap_exit ||
            (max_cycles > 0 && (int)(ap_uint<32>)csr_mcycle >= max_cycles)) {
            *cycles_output  = (int)(ap_uint<32>)csr_mcycle;
            *instret_output = (int)(ap_uint<32>)csr_minstret;
            // Run complete: drop the activity pin so the external counter
            // freezes on the final true RTL cycle count.
            *core_active = 0;
            return;
        }
    }
}
