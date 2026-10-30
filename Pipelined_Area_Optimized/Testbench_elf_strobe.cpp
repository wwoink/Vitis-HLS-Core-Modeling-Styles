// Testbench_elf_strobe.cpp -- C-simulation driver for the single-port
// write-strobe core (core_strobe/core.cpp built with -DCFG_DMEM_IMPL=1).
//
// Derived from ii1/Testbench_elf_lanes.cpp. The only differences are the
// dmem interface: one array of 36-bit words (dmem_strobe_word_t, core_types.h)
// instead of four byte lanes. Everything the result-checking code reads is the
// low 32 bits of each word; the top 4 bits are the write strobe field, which
// the core's C model (stage_memory.h, dm_write) leaves at 0.
//
// This testbench must be compiled with the SAME -DCFG_DMEM_IMPL=1 as the core,
// otherwise the extern below does not match the core's riscv_step() signature.

// --- Standard C++ Headers ---
#include <iostream>
#include <iomanip>
#include <cstring>
#include <cstdint>

// --- Vitis HLS Headers ---
#include <ap_int.h>

// --- Local Project Headers ---
#include "elf.h"
#include "elfFile.h"
#include "core.h"
#include "core_types.h"   // dmem_strobe_word_t (same directory as this file)

#if !defined(CFG_DMEM_IMPL) || CFG_DMEM_IMPL != 1
#error "Testbench_elf_strobe.cpp drives the strobe backend only: compile with -DCFG_DMEM_IMPL=1 (tb.cflags AND syn.cflags)."
#endif

// ============================================================================
// USER CONFIGURATION
// ============================================================================

// Increase this if median.riscv has not written tohost before the core returns.
#define MAX_CYCLES 500000

const bool ENABLE_CORE_DEBUG = false;
const bool ENABLE_MEMORY_INSPECTION = false;

// ============================================================================
// MEMORY ARRAYS
// ============================================================================
//
// The ELF contains both instructions and initialized data, so it is loaded
// into imem first and then copied into dmem before execution.
//
ap_uint<32> imem[RAM_SIZE];
ap_uint<32> dmem[RAM_SIZE];

// The core's actual data-memory interface: 36-bit words. dmem[] above stays as
// the loader target and the read-back window.
dmem_strobe_word_t dmem_s[RAM_SIZE];

static void pack_to_strobe_words() {
    for (unsigned i = 0; i < RAM_SIZE; ++i) {
        dmem_strobe_word_t w = 0;
        w.range(31, 0) = dmem[i];
        dmem_s[i] = w;
    }
}

static void unpack_from_strobe_words() {
    for (unsigned i = 0; i < RAM_SIZE; ++i) {
        dmem[i] = (ap_uint<32>)dmem_s[i].range(31, 0);
    }
}

// Globals provided by the core.
extern ap_uint<32> ENTRY_PC;
extern ap_uint<32> DTB_ADDR;
extern bool CORE_DEBUG;

// Instructions retired arrives through the instret_output port below, not from
// the core's csr_minstret global. Globals live inside the RTL and are not
// written back to the C testbench, so reading the global gives 0 under
// co-simulation; only interface outputs cross that boundary. Cycle counts must
// come from the RTL run, so the instruction count has to come from it too.
//
// One iteration of this core's loop is one modeled *cycle*, which retires an
// instruction only when no stall or flush occurs, whereas one iteration of the
// algorithmic core is one *instruction*. Cycles alone are not comparable
// between the two designs; cycles per retired instruction is.

extern void riscv_init();

extern void riscv_step(
    volatile uint32_t* imem,
    dmem_strobe_word_t* dmem,
    int max_cycles,
    int* cycles_output,
    int* instret_output,
    volatile ap_uint<1>* core_active,
    ap_uint<32> entry_pc,
    ap_uint<32> dtb_addr,
    ap_uint<1> start
);

int main(int argc, char* argv[]) {
    const char* elf_filename = "towers.riscv"; // rv32ui-p-add
    if (argc > 1) {
        elf_filename = argv[1];
    }

    std::cout << "[TESTBENCH] Loading ELF: " << elf_filename << "\n";

    std::memset(imem, 0, sizeof(imem));
    std::memset(dmem, 0, sizeof(dmem));

    // Load the complete ELF image into instruction memory.
    ElfFile loader(elf_filename);
    ENTRY_PC = loader.load_to_mem(imem, RAM_SIZE);

    // The program's initialized data must also be visible through dmem.
    std::memcpy(dmem, imem, sizeof(imem));

    // median.riscv does not require a DTB, but the current core interface
    // expects the argument.
    DTB_ADDR = 0;

    // Locate the tohost word used by the RISC-V test/runtime.
    unsigned tohost_idx = 0;
    if (loader.tohost_addr_found != 0) {
        tohost_idx = (loader.tohost_addr_found - DRAM_BASE) >> 2;

        std::cout << "[TESTBENCH] Detected .tohost at 0x"
                  << std::hex << loader.tohost_addr_found
                  << " (Index " << std::dec << tohost_idx << ")\n";
    } else {
        constexpr uint32_t DEFAULT_TOHOST_ADDR = 0x80001000;
        tohost_idx = (DEFAULT_TOHOST_ADDR - DRAM_BASE) >> 2;

        std::cout << "[TESTBENCH] WARNING: .tohost section not found; "
                  << "using default 0x" << std::hex << DEFAULT_TOHOST_ADDR
                  << std::dec << "\n";
    }

    if (tohost_idx >= RAM_SIZE) {
        std::cerr << "[TESTBENCH] ERROR: tohost index is outside RAM_SIZE.\n";
        return 1;
    }

    CORE_DEBUG = ENABLE_CORE_DEBUG;

#ifndef __SYNTHESIS__
    // C-simulation uses the core's software initialization path.
    riscv_init();
#endif

    int cycles_output = 0;
    int instret_output = 0;
    // Hardware-only pin: gates the external RTL cycle counter on the FPGA.
    // Meaningless in C-sim/co-sim, which have no real-cycle reference.
    ap_uint<1> core_active = 0;
    ap_uint<1> start = 1;

    std::cout << "[TESTBENCH] Starting simulation for at most "
              << MAX_CYCLES << " core-loop iterations...\n";

    pack_to_strobe_words();

    riscv_step(
        reinterpret_cast<volatile uint32_t*>(imem),
        dmem_s,
        MAX_CYCLES,
        &cycles_output,
        &instret_output,
        &core_active,
        ENTRY_PC,
        DTB_ADDR,
        start
    );

    // Fold the words back into the 32-bit view so the existing result-reading
    // and verification code below is unchanged.
    unpack_from_strobe_words();

    // Sanity: the C model never stores the strobe field. If any word has a
    // non-zero [35:32], the model and the RTL have diverged (or the testbench
    // was built against a different core).
    {
        unsigned dirty = 0;
        for (unsigned i = 0; i < RAM_SIZE; ++i) {
            if (dmem_s[i].range(35, 32) != 0) ++dirty;
        }
        if (dirty) {
            std::cout << "[TESTBENCH] WARNING: " << dirty
                      << " dmem words carry a non-zero strobe field after the run\n";
        }
    }

    const uint32_t tohost = static_cast<uint32_t>(dmem[tohost_idx]);

    std::cout << "[TESTBENCH] Core returned after "
              << cycles_output << " cycles.\n";

    // Modeled cycles per retired instruction. Multiply by the synthesized II
    // to get hardware cycles per instruction, which is the only figure directly
    // comparable against the algorithmic core.
    const uint64_t retired = (uint64_t)(unsigned)instret_output;
    std::cout << "[TESTBENCH] Instructions retired: " << retired << "\n";
    if (retired > 0) {
        std::cout << "[TESTBENCH] Modeled cycles per instruction: "
                  << ((double)cycles_output / (double)retired) << "\n";
    }

    std::cout << "[TESTBENCH] tohost = 0x"
              << std::hex << tohost << std::dec << "\n";

    bool passed = false;

    if (tohost & 1U) {
        const uint32_t exit_code = tohost >> 1;

        if (exit_code == 0) {
            std::cout << "[TESTBENCH] PASS\n";
            passed = true;
        } else {
            std::cout << "[TESTBENCH] FAIL (Code: "
                      << exit_code << ")\n";
        }
    } else {
        std::cout << "[TESTBENCH] TIMEOUT/INCOMPLETE: "
                  << "the program did not write a completed tohost value "
                  << "before the cycle limit.\n";
    }

    // Optional example inspection area. Update the address and interpretation
    // for the specific benchmark before enabling.
    if (passed && ENABLE_MEMORY_INSPECTION) {
        constexpr uint32_t data_addr = 0x80000000;
        const unsigned data_idx = (data_addr - DRAM_BASE) >> 2;

        std::cout << "\n[INSPECTION] Data beginning at 0x"
                  << std::hex << data_addr << std::dec << ":\n";

        for (int i = 0; i < 20 && data_idx + i < RAM_SIZE; ++i) {
            std::cout << "[" << i << "] "
                      << static_cast<int32_t>(dmem[data_idx + i]) << "\n";
        }
    }

    return passed ? 0 : 1;
}
