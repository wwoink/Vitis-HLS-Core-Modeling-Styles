// --- Standard C++ Headers ---
#include <iostream>
#include <iomanip>
#include <fstream>
#include <cstring>
#include <cstdint>
#include <vector>
#include <string>
#include <algorithm>
#include <filesystem>

// --- Vitis HLS Headers ---
#include <ap_int.h>

// --- Local Project Headers ---
#include "elf.h"
#include "elfFile.h"
#include "core.h"

// ============================================================================
// USER CONFIGURATION
// ============================================================================

// Change this for each benchmark. Path is relative to the repo's
// top-level "Benchmarks" folder -- see resolve_benchmark_path() below.
#define ELF_RELATIVE_PATH "rv32ui-p-benchmarks/qsort.riscv"

// Vitis runs C simulation from a build folder buried inside the
// component (e.g. Algorithmic_Style_Core/Algorithmic_Style_Core/hls/csim/build),
// and exactly how deep that is can change between Vitis versions/OSes.
// Rather than hardcode that depth, walk up from wherever we're actually
// running until we find the repo's "Benchmarks" folder. This makes the
// path work unmodified after a fresh git clone, regardless of machine
// or Vitis version.
static std::string resolve_benchmark_path(const std::string& relative_path) {
    namespace fs = std::filesystem;
    fs::path dir = fs::current_path();

    for (int i = 0; i < 20; ++i) {
        fs::path candidate = dir / "Benchmarks" / relative_path;
        if (fs::exists(candidate)) {
            return candidate.string();
        }
        fs::path parent = dir.parent_path();
        if (parent == dir) {
            break; // reached filesystem root without finding it
        }
        dir = parent;
    }

    // Fallback so the error message below is still informative.
    return "Benchmarks/" + relative_path;
}

// Match the pipelined-core benchmark runs as closely as possible.
#define MAX_CYCLES 500000

const bool ENABLE_CORE_DEBUG = false;
const bool ENABLE_MEMORY_INSPECTION = false;

// ============================================================================
// SPLIT MEMORY ARRAYS
// ============================================================================
//
// This non-pipelined comparison build uses the same split imem/dmem
// style as the pipelined benchmark setup.
//
ap_uint<32> imem[RAM_SIZE];
ap_uint<32> dmem[RAM_SIZE];

// ============================================================================
// EXTERNAL CORE STATE / FUNCTIONS
// ============================================================================

extern ap_uint<32> ENTRY_PC;
extern ap_uint<32> DTB_ADDR;
extern bool CORE_DEBUG;

extern void riscv_init();

extern void riscv_step(
    volatile uint32_t* imem,
    volatile uint32_t* dmem,
    int max_cycles,
    int* cycles_output,
    ap_uint<32> entry_pc,
    ap_uint<32> dtb_addr,
    ap_uint<1> start
);

// ============================================================================
// MAIN TESTBENCH
// ============================================================================

int main(int argc, char* argv[]) {
    std::string resolved_elf_path = resolve_benchmark_path(ELF_RELATIVE_PATH);
    const char* elf_filename = resolved_elf_path.c_str();

    // Optional command-line override for C-sim/manual runs.
    if (argc > 1) {
        elf_filename = argv[1];
    }

    std::cout << "[TESTBENCH] Loading ELF: " << elf_filename << "\n";

    std::memset(imem, 0, sizeof(imem));
    std::memset(dmem, 0, sizeof(dmem));

    ElfFile loader(elf_filename);
    ENTRY_PC = loader.load_to_mem(imem, RAM_SIZE);

    // Make initialized data visible through the data-memory port too.
    std::memcpy(dmem, imem, sizeof(imem));

    if (ENTRY_PC == 0) {
        std::cout << "[TESTBENCH] CRITICAL ERROR: Could not load ELF. ENTRY_PC is 0.\n";
        return 1;
    }

    // ------------------------------------------------------------------------
    // Locate .tohost
    // ------------------------------------------------------------------------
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
                  << "using default 0x"
                  << std::hex << DEFAULT_TOHOST_ADDR
                  << std::dec << "\n";
    }

    if (tohost_idx >= RAM_SIZE) {
        std::cerr << "[TESTBENCH] ERROR: tohost index is outside RAM_SIZE.\n";
        return 1;
    }

    // ------------------------------------------------------------------------
    // Initialize core state
    // ------------------------------------------------------------------------
    CORE_DEBUG = ENABLE_CORE_DEBUG;

#ifndef __SYNTHESIS__
    riscv_init();
    CORE_DEBUG = ENABLE_CORE_DEBUG;
#endif

    int final_cycle_count = 0;
    ap_uint<1> start = 1;

    std::cout << "[TESTBENCH] Starting simulation for at most "
              << MAX_CYCLES << " cycles...\n";

    riscv_step(
        reinterpret_cast<volatile uint32_t*>(imem),
        reinterpret_cast<volatile uint32_t*>(dmem),
        MAX_CYCLES,
        &final_cycle_count,
        ENTRY_PC,
        0,
        start
    );

    // ------------------------------------------------------------------------
    // Check result
    // ------------------------------------------------------------------------
    const uint32_t tohost = static_cast<uint32_t>(dmem[tohost_idx]);

    std::cout << "--------------------------------------------------\n";
    std::cout << "[TESTBENCH] Hardware Finished.\n";
    std::cout << "[TESTBENCH] Total Cycles Executed: "
              << final_cycle_count << "\n";
    std::cout << "[TESTBENCH] tohost = 0x"
              << std::hex << tohost << std::dec << "\n";
    std::cout << "--------------------------------------------------\n";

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
                  << "No completed odd tohost value was written before "
                  << "the cycle limit.\n";
    }

    // ------------------------------------------------------------------------
    // Optional memory inspection
    // ------------------------------------------------------------------------
    if (passed && ENABLE_MEMORY_INSPECTION) {
        constexpr uint32_t data_addr = 0x80000000;
        const unsigned data_idx = (data_addr - DRAM_BASE) >> 2;

        std::cout << "\n[INSPECTION] Data beginning at 0x"
                  << std::hex << data_addr << std::dec << ":\n";

        for (int i = 0; i < 20 && data_idx + i < RAM_SIZE; ++i) {
            std::cout << "[" << i << "] "
                      << static_cast<int32_t>(dmem[data_idx + i])
                      << "\n";
        }
    }

    return passed ? 0 : 1;
}