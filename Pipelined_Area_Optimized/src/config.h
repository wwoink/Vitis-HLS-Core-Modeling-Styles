#ifndef CORE_V2_CONFIG_H
#define CORE_V2_CONFIG_H

// ============================================================================
// core_v2 compile-time configuration surface
// ============================================================================
//
// Every switch here is a preprocessor constant, so it is usable both in
// `#if` blocks and in ordinary `if (CFG_X && ...)` conditions. In the second
// form the constant folds before scheduling and a disabled block synthesizes
// to nothing (this is exactly how the golden core already handled
// ENABLE_A_EXTENSION). Nothing in this file is ever a runtime register.
//
// Each switch is wrapped in `#ifndef` so a build can override it from the
// command line without editing this file, e.g.
//
//     syn.cflags=-I .../ii1/include -DCFG_ENABLE_A_EXT=1
//
// The DEFAULT values below reproduce ii1/pipelined_core_bytelane.cpp (the
// golden core) exactly. Any configuration other than the default has NO
// verification reference yet; see NOTES.md, "Non-default configurations".
//
// Golden-name mapping (for anyone diffing against the golden file):
//
//   golden                     core_v2
//   ---------------------      ---------------------------
//   ENABLE_A_EXTENSION         CFG_ENABLE_A_EXT
//   ENABLE_M_EXTENSION         CFG_ENABLE_M_EXT
//   ENABLE_FORWARDING          CFG_ENABLE_FORWARDING
//   EXIT_ON_TRAP               CFG_EXIT_ON_TRAP
//   ENABLE_TOHOST_EXIT         CFG_ENABLE_TOHOST_EXIT
//   ENABLE_HTIF_EMULATION      CFG_ENABLE_HTIF_ACK
//   ZERO_BASE_TEST             CFG_ZERO_BASE_ADDRESSING
//   (always on)                CFG_ENABLE_ZICSR
//   (always on)                CFG_ENABLE_TRAPS
//   (always on)                CFG_ENABLE_COUNTERS
//   (always on)                CFG_ENABLE_UART_MMIO
//   (always on)                CFG_ENABLE_CLINT_MMIO
//   (none)                     CFG_BRANCH_PREDICTOR
//
// The simulation-only debug print switch (CORE_DEBUG) is not a configuration
// axis; it lives in core_state.h because it is a global the testbench sets.

// ----------------------------------------------------------------------------
// ISA extensions
// ----------------------------------------------------------------------------

// A extension (LR.W / SC.W / AMO*.W). Default 0, matching golden.
// When 0: opcode 0x2F sets is_trap (the instruction is squashed) and the AMO
// datapath in the memory stage synthesizes away.
#ifndef CFG_ENABLE_A_EXT
#define CFG_ENABLE_A_EXT 0
#endif

// M extension (MUL/DIV/REM). Default 0, matching golden.
// The M datapath is carried over from the golden core verbatim but has never
// been validated in hardware or simulation (BRIEF: "M is not implemented").
// Enabling it is an experiment, not a supported configuration.
#ifndef CFG_ENABLE_M_EXT
#define CFG_ENABLE_M_EXT 0
#endif

// ----------------------------------------------------------------------------
// Privileged architecture
// ----------------------------------------------------------------------------

// Zicsr: CSRRW/CSRRS/CSRRC and their immediate forms. Default 1.
// When 0: those encodings raise an illegal-instruction trap (mcause 2), and
// csr_read()/csr_write() are never referenced, so every CSR register that no
// other enabled feature reads is pruned. ECALL/EBREAK/WFI/MRET are governed by
// CFG_ENABLE_TRAPS, not by this switch.
// Note: with Zicsr off, software cannot set mtvec; if traps are enabled they
// will vector to mtvec's reset value (0).
#ifndef CFG_ENABLE_ZICSR
#define CFG_ENABLE_ZICSR 1
#endif

// Trap handling: vectoring to mtvec with mepc/mcause/mtval updated, and MRET.
// Default 1.
// When 0: a faulting instruction is still squashed (no register write, no
// memory access -- is_trap is still set, so CFG_EXIT_ON_TRAP still works), but
// no CSR is written and no redirect is issued; execution continues at PC+4.
// MRET becomes an illegal instruction (squashed). The mtvec/mepc/mcause
// datapath synthesizes away.
#ifndef CFG_ENABLE_TRAPS
#define CFG_ENABLE_TRAPS 1
#endif

// Zicntr visibility: mcycle/minstret (and their user-mode aliases) via CSR
// reads, and the CLINT mtime alias via MMIO. Default 1.
// When 0: those CSR reads and the mtime MMIO reads return 0.
// The underlying 64-bit counters are NOT removed by this switch: the top-level
// interface needs them for the max_cycles bound and the cycles_output /
// instret_output ports. This switch removes only their software visibility.
#ifndef CFG_ENABLE_COUNTERS
#define CFG_ENABLE_COUNTERS 1
#endif

// Stop the run when a trapping instruction reaches writeback. Default 0
// (golden: EXIT_ON_TRAP 0).
#ifndef CFG_EXIT_ON_TRAP
#define CFG_EXIT_ON_TRAP 0
#endif

// ----------------------------------------------------------------------------
// Host interface (HTIF)
// ----------------------------------------------------------------------------

// Treat an odd store to <tohost> (0x80001000) as end-of-run. Default 1.
// Disable for Linux or any program that uses 0x80001000 as ordinary memory.
#ifndef CFG_ENABLE_TOHOST_EXIT
#define CFG_ENABLE_TOHOST_EXIT 1
#endif

// Acknowledge an even HTIF request to <tohost> by writing 1 to <fromhost>
// (0x80001040). Default 1. The acknowledge is DEFERRED to a later iteration
// that performs no data access -- see stage_memory.h. Do not un-defer it.
#ifndef CFG_ENABLE_HTIF_ACK
#define CFG_ENABLE_HTIF_ACK 1
#endif

// ----------------------------------------------------------------------------
// Memory-mapped I/O (emulated inside the core)
// ----------------------------------------------------------------------------

// 16550-style UART window at 0x10000xxx. Default 1.
// Loads return 0x60 (TX ready); stores are discarded in hardware and printed
// in C simulation. No real UART exists in the on-chip build; this window
// exists so a polling program still makes progress and so that the address
// never reaches the BRAM (it would alias into the program image).
#ifndef CFG_ENABLE_UART_MMIO
#define CFG_ENABLE_UART_MMIO 1
#endif

// CLINT: mtimecmp at 0x02004000/4, mtime (aliased to mcycle) at 0x0200BFF8/C.
// Default 1. Note the core never compares mtime against mtimecmp; no timer
// interrupt is ever raised. This is the golden behaviour.
#ifndef CFG_ENABLE_CLINT_MMIO
#define CFG_ENABLE_CLINT_MMIO 1
#endif

// ----------------------------------------------------------------------------
// Microarchitecture
// ----------------------------------------------------------------------------

// Operand forwarding EX/MEM -> EX and MEM/WB -> EX/ID. Default 1.
// When 0 the hazard unit stalls on every RAW dependency instead. The WB->ID
// bypass in run_decode_stage() is NOT governed by this switch (it exists to
// model same-cycle register-file write-then-read, not as a forwarding path),
// exactly as in golden.
#ifndef CFG_ENABLE_FORWARDING
#define CFG_ENABLE_FORWARDING 1
#endif

// Branch prediction policy. PHASE 2 -- only the null policy exists today.
//
// CFG_BP_NONE: no speculation. Fetch always proceeds to PC+4; branches, JAL and
// JALR are resolved in ID and redirect fetch one cycle later, killing the
// sequentially fetched instruction. Traps/MRET redirect from the registered
// EX/MEM stage. This is the golden behaviour.
//
// A phase-2 policy plugs into two seams, both in this order in core.cpp's
// INSTRUCTION_LOOP:
//   1. bp_predict_next_pc()   (branch_policy.h) -- supplies the default
//                              next PC that a redirect may override;
//   2. the ID-redirect block  (control.h compute_id_redirect + the loop) --
//                              becomes "redirect only on mispredict", and
//                              is where the predictor would be trained.
// Adding a policy must not touch the memory stage or the hazard unit.
#define CFG_BP_NONE 0

#ifndef CFG_BRANCH_PREDICTOR
#define CFG_BRANCH_PREDICTOR CFG_BP_NONE
#endif

// ----------------------------------------------------------------------------
// Data-memory backend
// ----------------------------------------------------------------------------
// How the memory stage reaches the data RAM. Both backends perform exactly one
// data-memory access per loop iteration (the II=1 invariant, stage_memory.h).
//
// CFG_DMEM_LANES (default, golden): four byte-wide ap_memory ports sharing one
//   word index. A sub-word store asserts only the lanes it writes. The glue
//   (hls_bram_glue_lanes_REFERENCE.v) merges the four ports onto one BRAM
//   port. Costs clock: four independently addressed ports fan the address and
//   write-enable nets out to four memories.
//
// CFG_DMEM_STROBE: ONE ap_memory port of 36-bit words. A store writes the
//   pre-shifted data in [31:0] and the 4-bit byte strobe in [35:32] in a single
//   access; the glue (hls_bram_glue_strb.v) routes the strobe to the BRAM's
//   byte-write-enable pins WEA[3:0], so the RAM does the splice. Loads read the
//   32-bit word ([35:32] read as 0). Because strobe and data travel on the same
//   d0 bus of the same port, they are aligned to the same clock by construction.
//   C simulation models the splice under #ifndef __SYNTHESIS__ (see dm_write);
//   Vitis RTL co-simulation does NOT model it and must not be used to verify
//   this backend.
//
// The top-level riscv_step() signature differs between the two, so the
// testbench must be compiled with the same -DCFG_DMEM_IMPL as the core.
#define CFG_DMEM_LANES  0
#define CFG_DMEM_STROBE 1

#ifndef CFG_DMEM_IMPL
#define CFG_DMEM_IMPL CFG_DMEM_LANES      // default unchanged: reproduces golden
#endif

// ----------------------------------------------------------------------------
// Area cuts (Agent B / BRIEF_AREA.md). Each default 0 = OFF = golden
// reproduced exactly. Setting a switch to 1 applies the cut. Every cut here
// is measured independently in AREA_NOTES.md before being recommended.
// ----------------------------------------------------------------------------

// NOTES.md 8.C1: forward_value_to_id() (control.h) re-checks
// can_forward_from_memwb(mem_wb) on rs1/rs2 after run_decode_stage() already
// substituted the same value under the same condition (the WB->ID bypass).
// The MEM/WB branch of forward_value_to_id is therefore provably dead code
// on the only caller (compute_id_redirect, always fed by run_decode_stage's
// output). Default 0 keeps the redundant mux (golden-identical). 1 removes
// the dead `else if` branch -- bit-identical result, one 32-bit 2:1 mux
// fewer per rs on the ID redirect path.
#ifndef CFG_AREA_CUT_ID_FORWARD_DUP
#define CFG_AREA_CUT_ID_FORWARD_DUP 0
#endif

// NOTES.md B3: medeleg/mideleg/mcountinhibit/satp are full 32-bit read/write
// registers that exist only for Linux/OpenSBI compatibility; the benchmarks
// never touch them (M-mode-only hart, no S-mode). Default 0 keeps them as
// golden: real registers, read back what was written. 1 treats them as
// WARL-zero sinks (spec-legal for an M-only hart): csr_read returns 0,
// csr_write is ignored, matching the existing behaviour of every other
// unimplemented CSR address (the `default: return 0` / `default: break`
// arms). The underlying globals stay declared (core.cpp's reset blocks write
// them, and that file is out of this agent's territory) but with no read or
// write path left in csr.h referencing them beyond the initial reset-to-0,
// synthesis should prune the now-dead registers.
#ifndef CFG_AREA_CUT_SINK_CSRS
#define CFG_AREA_CUT_SINK_CSRS 0
#endif

// NOTES.md B4: mcycle/minstret are 64-bit counters (128 FF + two 64-bit
// carry chains) but the interface only ever reads the low 32 bits
// (cycles_output/instret_output cast to (ap_uint<32>)) and max_cycles is a
// 32-bit int, so mcycleh/minstreth can never observe a nonzero high word
// within any run this core will ever be asked to do. Default 0 keeps golden
// (64-bit). 1 narrows the storage in core_state.h to 32 bits; csr.h's
// mcycleh/minstreth/cycleh/instreth reads return 0 directly instead of
// shifting (shifting a 32-bit value by 32 is not something this agent will
// rely on stage_memory.h -- out of territory -- doing safely). See
// AREA_NOTES.md for whether stage_memory.h's own `csr_mcycle >> 32` (mtime
// high-word MMIO read, CLINT) still compiles/behaves once csr_mcycle is
// 32-bit; that call site could not be edited to match.
#ifndef CFG_AREA_CUT_NARROW_COUNTERS
#define CFG_AREA_CUT_NARROW_COUNTERS 0
#endif

// ------------------------------------------------------------
// Area cuts, round 2 (core_cuts/, CUTS_NOTES.md). All default OFF.
// ------------------------------------------------------------
// CFG_AREA_CUT_SHARED_SHIFTER: SLL/SRL/SRA and SLLI/SRLI/SRAI share one
//   33-bit arithmetic right shifter; left shifts bit-reverse the operand and
//   the result (the Ibex technique). Golden builds one shifter per case.
// CFG_AREA_CUT_SHARED_ALU: OP and OP_IMM share one operand-B mux, one
//   adder/subtractor, one signed and one unsigned compare, and one set of
//   XOR/OR/AND. LOAD/STORE address generation reuses the same adder.
// CFG_AREA_CUT_DECODE_ONCE: decode() classifies the opcode once into one-hot
//   flags carried in DecodeOut; execute, the ID redirect and the ID/EX hazard
//   checks test a flag instead of re-comparing the 7-bit opcode. The 32-bit
//   instruction word is no longer carried: bit 30 is funct7[5] and the U-type
//   immediate is {funct7, rs2, rs1, funct3}.
// CFG_FIX_TRAP_WRONG_PATH: bug fix, not an area cut. A trap/MRET redirects
//   from the registered EX/MEM, one cycle late; the instruction behind it has
//   already executed by then and was being committed. 1 squashes it. Default 0
//   only so the golden-equivalence harness still reproduces the original.
#ifndef CFG_FIX_TRAP_WRONG_PATH
#define CFG_FIX_TRAP_WRONG_PATH 0
#endif
// CFG_AREA_CUT_CSR_ONE_WRITE: the six CSR ops compute one write value and one
//   write enable, so csr_write() is called once instead of at six sites.
// CFG_AREA_CUT_NO_REGFILE_RESET: the synthesis reset block leaves x1-x31
//   alone (FPGA flops power up 0; crt0 sets sp itself). Removes the register
//   file's second writer and its 31 write muxes.
// CFG_AREA_CUT_TRAP_TARGET_FLAG: EX/MEM carries a 1-bit is_mret instead of a
//   32-bit next_pc; the redirect reads mepc/mtvec directly. Only valid with
//   CFG_FIX_TRAP_WRONG_PATH, which guarantees no CSR write in between.
// CFG_RESOLVE_BRANCH_IN_EX: branches, JAL and JALR resolve in execute instead
//   of in decode. The redirect is taken combinationally from the freshly
//   computed EX result, so the penalty is two fetched instructions instead of
//   one -- but decode no longer needs its operands in the same cycle, which
//   removes the branch/JALR operand stalls AND is the precondition for holding
//   the register file in RAM rather than flip-flops (a RAM read costs a cycle,
//   which only fits if nothing consumes it in the decode stage).
//   Cycle counts change; instruction counts do not.
// CFG_TRACE_RETIRE: C-simulation diagnostic. Carries the PC down the pipeline
//   and prints one line per retired instruction, so two configurations can be
//   diffed to find the first point their instruction streams differ. Costs
//   pipeline-register width, so never synthesize with it on.
// CFG_REGFILE_RAM: hold the register file in two mirrored RAMs (one per read
//   port) instead of 32 partitioned flip-flop registers. A RAM read costs a
//   cycle, so this is only legal once nothing consumes the read in the same
//   stage -- i.e. with CFG_RESOLVE_BRANCH_IN_EX (static_assert below). Written
//   in C as two arrays written together; no hand-written RTL is involved.
#ifndef CFG_REGFILE_RAM
#define CFG_REGFILE_RAM 0
#endif
#ifndef CFG_TRACE_RETIRE
#define CFG_TRACE_RETIRE 0
#endif
#ifndef CFG_RESOLVE_BRANCH_IN_EX
#define CFG_RESOLVE_BRANCH_IN_EX 0
#endif
#ifndef CFG_AREA_CUT_CSR_ONE_WRITE
#define CFG_AREA_CUT_CSR_ONE_WRITE 0
#endif
#ifndef CFG_AREA_CUT_NO_REGFILE_RESET
#define CFG_AREA_CUT_NO_REGFILE_RESET 0
#endif
#ifndef CFG_AREA_CUT_TRAP_TARGET_FLAG
#define CFG_AREA_CUT_TRAP_TARGET_FLAG 0
#endif
#ifndef CFG_AREA_CUT_SHARED_SHIFTER
#define CFG_AREA_CUT_SHARED_SHIFTER 0
#endif
#ifndef CFG_AREA_CUT_SHARED_ALU
#define CFG_AREA_CUT_SHARED_ALU 0
#endif
#ifndef CFG_AREA_CUT_DECODE_ONCE
#define CFG_AREA_CUT_DECODE_ONCE 0
#endif

// ----------------------------------------------------------------------------
// Address map
// ----------------------------------------------------------------------------

// Zero-base bring-up addressing (golden: ZERO_BASE_TEST 1).
// 1: byte addresses >= DRAM_BASE index memory from 0; lower addresses index
//    directly. Lets zero-based directed tests and ELF absolute DRAM addresses
//    share one memory image.
// 0: synthesis indexes byte_addr >> 2; simulation indexes relative to the
//    27-bit-masked DRAM_BASE.
#ifndef CFG_ZERO_BASE_ADDRESSING
#define CFG_ZERO_BASE_ADDRESSING 1
#endif

// ----------------------------------------------------------------------------
// Sanity checks
// ----------------------------------------------------------------------------

#define CFG_V2_IS_BOOL(x) ((x) == 0 || (x) == 1)

static_assert(CFG_V2_IS_BOOL(CFG_ENABLE_A_EXT),          "CFG_ENABLE_A_EXT must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_ENABLE_M_EXT),          "CFG_ENABLE_M_EXT must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_ENABLE_ZICSR),          "CFG_ENABLE_ZICSR must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_ENABLE_TRAPS),          "CFG_ENABLE_TRAPS must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_ENABLE_COUNTERS),       "CFG_ENABLE_COUNTERS must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_EXIT_ON_TRAP),          "CFG_EXIT_ON_TRAP must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_ENABLE_TOHOST_EXIT),    "CFG_ENABLE_TOHOST_EXIT must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_ENABLE_HTIF_ACK),       "CFG_ENABLE_HTIF_ACK must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_ENABLE_UART_MMIO),      "CFG_ENABLE_UART_MMIO must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_ENABLE_CLINT_MMIO),     "CFG_ENABLE_CLINT_MMIO must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_ENABLE_FORWARDING),     "CFG_ENABLE_FORWARDING must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_ZERO_BASE_ADDRESSING),  "CFG_ZERO_BASE_ADDRESSING must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_AREA_CUT_ID_FORWARD_DUP),"CFG_AREA_CUT_ID_FORWARD_DUP must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_AREA_CUT_SINK_CSRS),     "CFG_AREA_CUT_SINK_CSRS must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_AREA_CUT_NARROW_COUNTERS),"CFG_AREA_CUT_NARROW_COUNTERS must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_FIX_TRAP_WRONG_PATH),     "CFG_FIX_TRAP_WRONG_PATH must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_REGFILE_RAM),              "CFG_REGFILE_RAM must be 0 or 1");
static_assert(!CFG_REGFILE_RAM || CFG_RESOLVE_BRANCH_IN_EX,
              "CFG_REGFILE_RAM requires CFG_RESOLVE_BRANCH_IN_EX: a RAM read cannot be consumed in decode");
static_assert(CFG_V2_IS_BOOL(CFG_RESOLVE_BRANCH_IN_EX),     "CFG_RESOLVE_BRANCH_IN_EX must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_AREA_CUT_CSR_ONE_WRITE),   "CFG_AREA_CUT_CSR_ONE_WRITE must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_AREA_CUT_NO_REGFILE_RESET),"CFG_AREA_CUT_NO_REGFILE_RESET must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_AREA_CUT_TRAP_TARGET_FLAG),"CFG_AREA_CUT_TRAP_TARGET_FLAG must be 0 or 1");
static_assert(!CFG_AREA_CUT_TRAP_TARGET_FLAG || CFG_FIX_TRAP_WRONG_PATH,
              "CFG_AREA_CUT_TRAP_TARGET_FLAG requires CFG_FIX_TRAP_WRONG_PATH");
static_assert(CFG_V2_IS_BOOL(CFG_AREA_CUT_SHARED_SHIFTER), "CFG_AREA_CUT_SHARED_SHIFTER must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_AREA_CUT_SHARED_ALU),     "CFG_AREA_CUT_SHARED_ALU must be 0 or 1");
static_assert(CFG_V2_IS_BOOL(CFG_AREA_CUT_DECODE_ONCE),    "CFG_AREA_CUT_DECODE_ONCE must be 0 or 1");

static_assert(CFG_DMEM_IMPL == CFG_DMEM_LANES || CFG_DMEM_IMPL == CFG_DMEM_STROBE,
              "CFG_DMEM_IMPL must be CFG_DMEM_LANES (0) or CFG_DMEM_STROBE (1)");

// Only the null branch policy exists in phase 1.
static_assert(CFG_BRANCH_PREDICTOR == CFG_BP_NONE,
              "CFG_BRANCH_PREDICTOR: only CFG_BP_NONE is implemented (phase 2 adds more)");

#endif // CORE_V2_CONFIG_H
