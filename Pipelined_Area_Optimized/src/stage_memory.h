#ifndef CORE_V2_STAGE_MEMORY_H
#define CORE_V2_STAGE_MEMORY_H

#include <ap_int.h>
#include <cstdint>
#include <iostream>
#include "config.h"
#include "core_types.h"
#include "core_state.h"
#include "memmap.h"

// ============================================================================
// Stage: Memory
// ============================================================================
// Section of core.cpp (single translation unit) -- see core.cpp.
//
// Golden lines 786-1098 were one 317-line function. It is now a dispatcher,
// memory(), that keeps the golden's top-level `if / else if / else if / else if`
// chain intact, and four helpers that hold the body of each arm.
//
// ***** THE SINGLE MOST IMPORTANT INVARIANT IN THIS CORE *****
//
//   Exactly ONE data-memory access per byte lane per loop iteration.
//
// The four arms of the chain in memory() -- atomic, load, store, deferred HTIF
// acknowledge -- are mutually exclusive, so at most one of them touches dmem
// in any iteration. That exclusivity is what lets the scheduler reach II=1
// without any DEPENDENCE promise. Adding a second access on any lane in one
// iteration (a read-modify-write, an unconditional store, an ack issued in the
// same arm as the store that requested it) puts II back to 2 and halves the
// core's performance. The atomic arm performs a read AND a write of the same
// word, which the golden accepts because the A extension is disabled; with
// CFG_ENABLE_A_EXT == 1 that arm is the one exception and II is not II=1.
//
// The golden used early `return m;` statements inside the load and store arms
// for the MMIO cases. Those returns skipped the RAM access and the rest of the
// function; here each MMIO case is an `else if` ahead of the RAM access inside
// its arm, which has the same effect (the deferred-ack arm was never reachable
// from inside the load/store arms in either form).
//
// Helper -> golden lines:
//   DMemLanes/dm_read/dm_write   747-784  (verbatim)
//   mem_atomic                   819-876
//   mem_load                     880-952
//   mem_store                    956-1071
//   mem_htif_ack                 1072-1096
//   memory                       786-810 + the chain (dispatcher)

// ============================================================
// Byte-lane data memory
// ============================================================
// The data memory is presented as four byte-wide arrays sharing one word index
// instead of one 32-bit array. This is what removes the read-modify-write that
// held II at 2: a sub-word store now asserts only the lanes it writes, so no
// store ever has to read the old word first.
//
// Measured: with exactly one memory access per iteration the scheduler reaches
// II=1 with no DEPENDENCE promise (see ii1/results.csv, 'norwm8'). The
// read-modify-write was the whole reason a store needed two ordered accesses.
//
// Hardware note: the BRAM controller already carries four byte enables -- the
// existing glue drives them as {4{dmem_we0}}. Four ap_memory ports emit four
// address/data/we sets with identical addresses, so the glue merges them by
// taking any one address and OR-ing the four write-enable bits.
//
// Hardware note 2 (hard-won): an INACTIVE lane's address is a don't-care ('bx
// in the generated RTL). Any glue that reads a lane's address must first check
// that lane's chip enable. Nothing in this C reads a lane address, and
// dm_write only touches lanes whose `we` bit is set; keep it that way.
//
// Two backends implement the same three-item contract -- a handle type `DMem`,
// `dm_read(m, i)` and `dm_write(m, i, v, we)` -- selected by CFG_DMEM_IMPL
// (config.h). Everything below the backend section is backend-agnostic.

#if CFG_DMEM_IMPL == CFG_DMEM_LANES
// ---------------- Backend 1: four byte lanes (golden) ----------------
struct DMemLanes {
    uint8_t* b0;
    uint8_t* b1;
    uint8_t* b2;
    uint8_t* b3;
};
typedef DMemLanes DMem;

static inline ap_uint<32> dm_read(const DMemLanes& m, ap_uint<16> i) {
    #pragma HLS INLINE
    return ((ap_uint<32>)m.b3[i] << 24) | ((ap_uint<32>)m.b2[i] << 16)
         | ((ap_uint<32>)m.b1[i] <<  8) | ((ap_uint<32>)m.b0[i]);
}

// we is a per-lane write enable, bit k enabling byte k of the word.
static inline void dm_write(const DMemLanes& m, ap_uint<16> i,
                            ap_uint<32> v, ap_uint<4> we) {
    #pragma HLS INLINE
    if (we[0]) m.b0[i] = (uint8_t)( v        & 0xFF);
    if (we[1]) m.b1[i] = (uint8_t)((v >>  8) & 0xFF);
    if (we[2]) m.b2[i] = (uint8_t)((v >> 16) & 0xFF);
    if (we[3]) m.b3[i] = (uint8_t)((v >> 24) & 0xFF);
}

#elif CFG_DMEM_IMPL == CFG_DMEM_STROBE
// ---------------- Backend 2: one port, packed byte strobe ----------------
// One ap_memory port of dmem_strobe_word_t (core_types.h): [31:0] data,
// [35:32] byte-write strobe. A store is ONE write of {we, v}; the BRAM glue
// (hls_bram_glue_strb.v) puts [35:32] on WEA[3:0] and the RAM commits only
// the strobed bytes. Strobe and data share the port's d0 bus, so they cannot
// land in different clock cycles -- that is the reason for packing rather
// than a separate ap_none strobe port.
//
// C SIMULATION DIFFERS FROM THE SYNTHESIZED DESIGN, DELIBERATELY. In C,
// `m[i] = word` would overwrite all four bytes, so under #ifndef __SYNTHESIS__
// dm_write reproduces the WEA splice (read old, merge by byte mask, write with
// the strobe field cleared). That read exists only in the C model; the
// synthesized path is the single write in the #else branch. Consequences:
//   * C simulation is the behavioural reference for this backend.
//   * Vitis RTL co-simulation does NOT model WEA (its ap_memory model stores
//     the whole 36-bit word), so cosim of a program with sub-word stores will
//     disagree with hardware. Do not use cosim to verify the strobe build.
struct DMemStrobe {
    dmem_strobe_word_t* m;
};
typedef DMemStrobe DMem;

static inline ap_uint<32> dm_read(const DMemStrobe& m, ap_uint<16> i) {
    #pragma HLS INLINE
    dmem_strobe_word_t w = m.m[i];
    return (ap_uint<32>)w.range(DMEM_DATA_BITS - 1, 0);
}

// we is the byte-write strobe, bit k enabling byte k of the word.
static inline void dm_write(const DMemStrobe& m, ap_uint<16> i,
                            ap_uint<32> v, ap_uint<4> we) {
    #pragma HLS INLINE
    #ifndef __SYNTHESIS__
        // C simulation only: what WEA does in hardware.
        ap_uint<32> mask = 0;
        if (we[0]) mask |= 0x000000FF;
        if (we[1]) mask |= 0x0000FF00;
        if (we[2]) mask |= 0x00FF0000;
        if (we[3]) mask |= 0xFF000000;
        ap_uint<32> old = (ap_uint<32>)m.m[i].range(DMEM_DATA_BITS - 1, 0);
        dmem_strobe_word_t w = 0;                       // strobe field stays 0 in the model
        w.range(DMEM_DATA_BITS - 1, 0) = (old & ~mask) | (v & mask);
        m.m[i] = w;
    #else
        // Synthesis: one write, no read. [35:32] = strobe, [31:0] = data.
        dmem_strobe_word_t w;
        w.range(DMEM_DATA_BITS - 1, 0) = v;
        w.range(DMEM_STROBE_WORD_BITS - 1, DMEM_DATA_BITS) = we;
        m.m[i] = w;
    #endif
}
#endif // CFG_DMEM_IMPL

// ------------------------------------------------------------
// Arm 1: ATOMIC MEMORY OPERATIONS (A-EXTENSION)
// ------------------------------------------------------------
static inline void mem_atomic(const DMem& dmem, const ExecOut& e, MemOut& m,
                              unsigned ea_u, unsigned d_idx) {
    #pragma HLS INLINE
    #ifndef __SYNTHESIS__
    if (d_idx >= RAM_SIZE) {
        m.value = 0; // Fault
    } else
    #endif
    {
        uint32_t loaded_raw = (uint32_t)dm_read(dmem, d_idx);
        ap_int<32> loaded_val = (ap_int<32>)loaded_raw;
        ap_int<32> write_val = 0;
        bool do_write = false;

        // Load Reserved (LR.W)
        if (e.atomic_op == 0x02) {
            lr_addr = ea_u;
            lr_valid = true;
            m.value = loaded_val;
            do_write = false;
            if(CORE_DEBUG) std::cout << "[AMO] LR at 0x" << std::hex << ea_u << std::dec << "\n";
        }
        // Store Conditional (SC.W)
        else if (e.atomic_op == 0x03) {
            if (lr_valid && lr_addr == ea_u) {
                write_val = e.store_val;
                do_write = true;
                m.value = 0; // Success
                lr_valid = false;
            } else {
                do_write = false;
                m.value = 1; // Failure
            }
            if(CORE_DEBUG) std::cout << "[AMO] SC at 0x" << std::hex << ea_u << (do_write ? " Success" : " Fail") << std::dec << "\n";
        }
        // AMO Read-Modify-Write Operations
        else {
            ap_int<32> op_b = e.store_val;
            do_write = true;
            switch (e.atomic_op) {
                case 0x01: write_val = op_b; break; // AMOSWAP
                case 0x00: write_val = loaded_val + op_b; break; // AMOADD
                case 0x04: write_val = loaded_val ^ op_b; break; // AMOXOR
                case 0x0C: write_val = loaded_val & op_b; break; // AMOAND
                case 0x08: write_val = loaded_val | op_b; break; // AMOOR
                case 0x10: write_val = (loaded_val < op_b) ? loaded_val : op_b; break; // AMOMIN
                case 0x14: write_val = (loaded_val > op_b) ? loaded_val : op_b; break; // AMOMAX
                case 0x18: write_val = ((ap_uint<32>)loaded_val < (ap_uint<32>)op_b) ? loaded_val : op_b; break; // AMOMINU
                case 0x1C: write_val = ((ap_uint<32>)loaded_val > (ap_uint<32>)op_b) ? loaded_val : op_b; break; // AMOMAXU
                default: do_write = false; break;
            }
            m.value = loaded_val; // AMOs write original value to Rd
        }

        if (do_write) {
            dm_write(dmem, d_idx, (ap_uint<32>)write_val, 0xF);   // atomics are word-sized
            lr_valid = false;
        }
    }
}

// ------------------------------------------------------------
// Arm 2: NORMAL LOAD
// ------------------------------------------------------------
static inline void mem_load(const DMem& dmem, const ExecOut& e, MemOut& m,
                            unsigned ea_u, unsigned d_idx, unsigned byte_off) {
    #pragma HLS INLINE
    // ----------------------------------------------------------------
    // MMIO READ: UART
    // ----------------------------------------------------------------
    if (CFG_ENABLE_UART_MMIO && (ea_u & mmio::UART_MASK) == mmio::UART_MATCH) {
        // No UART is mapped in the on-chip build. Reading dmem here would
        // be a real BRAM access at addr_to_idx(0x10000000) = 0x4000000,
        // far outside a 64K-word memory, so the address bus would truncate
        // and silently alias into the program image. Report TX-ready so a
        // polling program still makes progress.
        m.value = 0x60;
        m.reg_write = true;
    }
    // ----------------------------------------------------------------
    // MMIO: CLINT (emulated internally)
    // ----------------------------------------------------------------
    // mtimecmp (0x2004000) - Timer Compare Register
    else if (CFG_ENABLE_CLINT_MMIO && ea_u == mmio::MTIMECMP_LO) {
        m.value = (ap_int<32>)(mtimecmp & 0xFFFFFFFF);
        m.reg_write = true;
    }
    else if (CFG_ENABLE_CLINT_MMIO && ea_u == mmio::MTIMECMP_HI) {
        m.value = (ap_int<32>)(mtimecmp >> 32);
        m.reg_write = true;
    }
    // mtime (0x200BFF8) - Current Time (Aliased to csr_mcycle)
    else if (CFG_ENABLE_CLINT_MMIO && ea_u == mmio::MTIME_LO) {
        ap_int<32> v = 0;
        if (CFG_ENABLE_COUNTERS) v = (ap_int<32>)(csr_mcycle & 0xFFFFFFFF);
        m.value = v;
        m.reg_write = true;
    }
    else if (CFG_ENABLE_CLINT_MMIO && ea_u == mmio::MTIME_HI) {
        ap_int<32> v = 0;
        if (CFG_ENABLE_COUNTERS) v = (ap_int<32>)(ap_uint<32>)(csr_mcycle >> 32);
        m.value = v;
        m.reg_write = true;
    }
    // ----------------------------------------------------------------
    // STANDARD RAM READ
    // ----------------------------------------------------------------
    else {
        #ifndef __SYNTHESIS__
        if (d_idx >= RAM_SIZE) {
            if(CORE_DEBUG) std::cerr << "[MEM] Load OOB: EA=0x" << std::hex << ea_u << "\n";
            m.value = 0;
        } else
        #endif
        {
            // Aligned access: the addressed element lives entirely within
            // word0. byte_off only selects the byte/halfword lane for
            // LB/LBU/LH/LHU; it never crosses into the next word.
            uint32_t raw_w0 = (uint32_t)dm_read(dmem, d_idx);
            ap_uint<32> word0 = (ap_uint<32>)raw_w0;

            ap_uint<32> raw_val_32 = word0 >> (byte_off * 8);
            ap_int<32> loaded_val = 0;
            m.reg_write = true;

            switch ((unsigned)e.funct3) {
                case 0: loaded_val = (ap_int<32>)((ap_int<8>)raw_val_32.range(7, 0)); break; // LB
                case 1: loaded_val = (ap_int<32>)((ap_int<16>)raw_val_32.range(15, 0)); break; // LH
                case 2: loaded_val = (ap_int<32>)raw_val_32; break; // LW
                case 4: loaded_val = (ap_int<32>)((ap_uint<32>)raw_val_32.range(7, 0)); break; // LBU
                case 5: loaded_val = (ap_int<32>)((ap_uint<32>)raw_val_32.range(15, 0)); break; // LHU
                default: m.reg_write = false; break;
            }
            m.value = loaded_val;
        }
    }
}

// ------------------------------------------------------------
// Arm 3: NORMAL STORE
// ------------------------------------------------------------
static inline void mem_store(const DMem& dmem, const ExecOut& e, MemOut& m,
                             unsigned ea_u, unsigned d_idx, unsigned byte_off) {
    #pragma HLS INLINE
    // Any standard write invalidates a Load Reservation
    lr_valid = false;

    // ----------------------------------------------------------------
    // MMIO: UART Write
    // ----------------------------------------------------------------
    if (CFG_ENABLE_UART_MMIO && (ea_u & mmio::UART_MASK) == mmio::UART_MATCH) {
        // Discarded in hardware: no UART is mapped, and writing dmem here
        // would alias outside the 64K-word memory (see the load path).
        #ifndef __SYNTHESIS__
            // Simulation: Print character
            if ((ea_u & 0xFF) == 0x00) {
                char c = (char)(e.store_val & 0xFF);
                std::cout << c << std::flush;
            }
        #endif
        m.reg_write = false;
    }
    // ----------------------------------------------------------------
    // MMIO: CLINT (Timer Compare)
    // ----------------------------------------------------------------
    else if (CFG_ENABLE_CLINT_MMIO && ea_u == mmio::MTIMECMP_LO) {
        mtimecmp = (mtimecmp & 0xFFFFFFFF00000000) | (ap_uint<32>)e.store_val;
        if(CORE_DEBUG) std::cout << "[CLINT] mtimecmp Low Update: " << std::hex << mtimecmp << std::dec << "\n";
    }
    else if (CFG_ENABLE_CLINT_MMIO && ea_u == mmio::MTIMECMP_HI) {
        mtimecmp = (mtimecmp & 0x00000000FFFFFFFF) | ((ap_uint<64>)e.store_val << 32);
        if(CORE_DEBUG) std::cout << "[CLINT] mtimecmp High Update: " << std::hex << mtimecmp << std::dec << "\n";
    }
    // ----------------------------------------------------------------
    // STANDARD RAM STORE
    // ----------------------------------------------------------------
    else {
        #ifndef __SYNTHESIS__
        if (d_idx >= RAM_SIZE) {
            if(CORE_DEBUG) std::cerr << "[MEM] Store OOB: EA=0x" << std::hex << ea_u << "\n";
        } else
        #endif
        {
            // Aligned access: the stored element lives entirely within word0,
            // Lane-selective store: no read of the old word. This is the change
            // that removes the read-modify-write, and with it the second
            // ordered memory access that held the loop at II=2. byte_off picks
            // the lane; funct3 picks how many lanes.
            ap_uint<32> store_val = (ap_uint<32>)e.store_val;
            ap_uint<4>  we = 0;
            switch ((unsigned)e.funct3) {
                case 0: we = (ap_uint<4>)(0x1 << byte_off); break; // SB
                case 1: we = (ap_uint<4>)(0x3 << byte_off); break; // SH
                case 2: we = (ap_uint<4>)0xF;               break; // SW
            }
            ap_uint<32> word0 = store_val << (byte_off * 8);
            dm_write(dmem, d_idx, word0, we);

            // ----------------------------------------------------------------
            // OPTIONAL HTIF / TOHOST COMPLETION DETECTOR
            // ----------------------------------------------------------------
            // Standard RISC-V tests and ELF benchmarks report final completion
            // by writing an odd value to 0x80001000 <tohost>:
            //   0x1                  -> pass
            //   (exit_code << 1) | 1 -> fail
            //
            // Some programs also write even HTIF request values to tohost
            // during normal execution. Those must not stop the core.
            //
            // Disable CFG_ENABLE_TOHOST_EXIT when running Linux or any program
            // that may use 0x80001000 as ordinary memory.
#if CFG_ENABLE_TOHOST_EXIT
            if (ea_u == mmio::TOHOST &&
                (((ap_uint<32>)e.store_val & 1) != 0)) {

                is_finished = true;

                if (CORE_DEBUG) {
                    std::cout << "[TOHOST] Completion write detected: 0x"
                              << std::hex << (unsigned)(ap_uint<32>)e.store_val
                              << std::dec << "\n";
                }
            }
#endif

            // ----------------------------------------------------------------
            // OPTIONAL HTIF HOST EMULATION
            // ----------------------------------------------------------------
            // Some ELF benchmarks write an even request value to
            // 0x80001000 <tohost>, then poll 0x80001040 <fromhost> until the
            // simulated host acknowledges the request. This logic must also
            // be synthesized for RTL co-simulation, so it is not hidden by
            // __SYNTHESIS__.
#if CFG_ENABLE_HTIF_ACK
            // Record the request only. The <fromhost> store is issued later,
            // on an invocation that touches no data memory, so that it never
            // competes with this store for the dmem port.
            if (ea_u == mmio::TOHOST &&
                (((ap_uint<32>)e.store_val & 1) == 0)) {

                htif_ack_pending = true;

                if (CORE_DEBUG) {
                    std::cout << "[HTIF] Request 0x"
                              << std::hex << (unsigned)(ap_uint<32>)e.store_val
                              << " recorded; fromhost acknowledge deferred"
                              << std::dec << "\n";
                }
            }
#endif
            // ----------------------------------------------------------------

            if(CORE_DEBUG) std::cout << "[MEM] Stored 0x" << std::hex << (int)e.store_val << " to 0x" << ea_u << std::dec << "\n";
        }
    }
}

#if CFG_ENABLE_HTIF_ACK
// ------------------------------------------------------------
// Arm 4: DEFERRED HTIF ACKNOWLEDGE
// ------------------------------------------------------------
// Reached only when this instruction performs no atomic, load, or store,
// which is the majority of instructions and, crucially, includes the branch
// in the guest's fromhost polling loop. Being in a branch that excludes the
// data store above lets both writes bind to the same dmem port access.
//
// Do NOT move this into the store arm or make it unconditional: that is the
// "two stores in one invocation" shape that held the loop at II=5.
static inline void mem_htif_ack(const DMem& dmem) {
    #pragma HLS INLINE
    const unsigned fromhost_idx = addr_to_idx(mmio::FROMHOST);

#ifndef __SYNTHESIS__
    if (fromhost_idx < RAM_SIZE) {
        dm_write(dmem, fromhost_idx, 1, 0xF);
    }
#else
    dm_write(dmem, fromhost_idx, 1, 0xF);
#endif
    htif_ack_pending = false;

    if (CORE_DEBUG) {
        std::cout << "[HTIF] Deferred fromhost acknowledge issued\n";
    }
}
#endif

// ------------------------------------------------------------
// Dispatcher
// ------------------------------------------------------------
MemOut memory(const DMem& dmem, const ExecOut& e) {
    #pragma HLS INLINE
    MemOut m;
#if CFG_TRACE_RETIRE
    m.dbg_pc = e.dbg_pc;
#endif
    m.is_trap = e.is_trap;

    // Local copies that may be suppressed by trap
    bool mem_read  = e.mem_read;
    bool mem_write = e.mem_write;
    bool reg_write = e.reg_write;

    if (e.is_trap) {
        mem_read  = false;
        mem_write = false;
        reg_write = false;
    }

    m.value     = e.alu_result;
    m.rd        = e.rd;
    m.reg_write = reg_write;

    unsigned ea_u     = (unsigned)e.alu_result;
    unsigned d_idx    = addr_to_idx(ea_u);        // Synthesis: ea_u>>2, Sim: array-relative
    unsigned byte_off = ea_u & 0x3;

    // The four arms below are mutually exclusive. At most one touches dmem.
    // See the invariant at the top of this file before editing this chain.

    // Gate on the compile-time constant as well as the runtime flag. e.is_atomic
    // arrives as a struct field through the EX/MEM register, so with the constant
    // alone Vitis cannot fold this block away across the run_memory_stage module
    // boundary -- the AMO read and write stayed in the schedule and held the
    // stage at II=3 even with the extension disabled.
    // (Note: as in golden, this arm is NOT suppressed by e.is_trap. An atomic
    // that reaches here never has is_trap set -- exec_atomic sets one or the
    // other -- so the two conditions never coincide.)
    if (CFG_ENABLE_A_EXT && e.is_atomic) {
        mem_atomic(dmem, e, m, ea_u, d_idx);
    }
    else if (mem_read) {
        mem_load(dmem, e, m, ea_u, d_idx, byte_off);
    }
    else if (mem_write) {
        mem_store(dmem, e, m, ea_u, d_idx, byte_off);
    }
#if CFG_ENABLE_HTIF_ACK
    else if (htif_ack_pending) {
        mem_htif_ack(dmem);
    }
#endif
    return m;
}

#endif // CORE_V2_STAGE_MEMORY_H
