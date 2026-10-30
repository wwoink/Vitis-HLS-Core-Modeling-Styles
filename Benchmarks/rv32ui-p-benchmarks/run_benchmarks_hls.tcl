##############################################################################
# run_benchmarks_hls.tcl -- run the rebuilt riscv-tests benchmarks on the
# pipelined HLS softcore (KCU116, JTAG2AXI) and report true RTL cycles.
#
#   xsdb run_benchmarks_hls.tcl
#
# Build the images first:  wsl make -C Benchmarks/rv32ui-p-benchmarks/port
#
# The HLS counterpart of Ibex_KCU116/sw/run_benchmarks_ibex.tcl. Same binaries,
# same measurement, so the cycle counts are directly comparable.
#
# These are the rebuilt binaries from this directory, NOT the prebuilt ones in
# the parent. Those drive a 16550 UART at 0x10000000 -- which this core cannot
# even address, since dmem_address0 is a 16-bit word index and 0x10000000
# truncates to dmem word 0.
##############################################################################

set HERE [file dirname [file normalize [info script]]]

# load_bin.tcl lives in scripts/ beside the run scripts in the lab bundle, and
# in Ibex_KCU116/scripts in the repo. Try both so one copy serves both layouts.
set _lb ""
foreach _c [list [file join $HERE scripts load_bin.tcl] \
                 [file join $HERE .. scripts load_bin.tcl] \
                 [file join $HERE .. .. Ibex_KCU116 scripts load_bin.tcl] \
                 [file join $HERE .. .. .. Ibex_KCU116 scripts load_bin.tcl] \
                 [file join $HERE .. .. .. .. Ibex_KCU116 scripts load_bin.tcl]] {
    if {[file exists $_c]} { set _lb $_c; break }
}
if {$_lb eq ""} { error "cannot locate load_bin.tcl" }
source $_lb

set BENCHMARKS {vvadd median towers multiply memcpy qsort rsort dhrystone}

# imem and dmem are separate memories (two independent ap_memory ports), so
# every image is downloaded twice.
set IMEM_BASE 0x80000000
set DMEM_BASE 0xC0000000
set CTRL_BASE 0x40000000
set GPIO_BASE 0x40010000
set ARM_BASE  0x40020000

set REG_APCTRL  [expr {$CTRL_BASE + 0x00}]
set REG_MAXCYC  [expr {$CTRL_BASE + 0x10}]
set REG_CYCLES  [expr {$CTRL_BASE + 0x18}]
set REG_INSTRET [expr {$CTRL_BASE + 0x28}]
set REG_ENTRYPC [expr {$CTRL_BASE + 0x38}]
set REG_DTBADDR [expr {$CTRL_BASE + 0x40}]
set GPIO_CYC_LO [expr {$GPIO_BASE + 0x0}]
set GPIO_CYC_HI [expr {$GPIO_BASE + 0x8}]
set REG_ARM      [expr {$ARM_BASE + 0x0}]
# Channel 2 of the same GPIO is a hardwired core ID. The pipelined and
# algorithmic cores have identical register maps, so this is the only way to
# prove which bitstream is loaded -- set EXPECT_CORE_ID below to match.
set REG_CORE_ID  [expr {$ARM_BASE + 0x8}]

# Which core this run is meant for. 0xC0DE0001 = pipelined (structural),
# 0xC0DE0002 = algorithmic (in-order baseline), 0xC0DE0003 = ii1 (byte-lane
# II=1 build of the pipelined core). Change this when you swap
# bitstreams; the script refuses to run against the other one so a result can
# never be filed under the wrong core.
set EXPECT_CORE_ID 0xC0DE0001

set ENTRY_PC   0x80000000
set TOHOST_RV  0x80001000
set CORE_CLOCK_MHZ 100
set TARGET_ID {}

proc riscv_to_dmem {addr} {
    global DMEM_BASE
    return [expr {$DMEM_BASE + ($addr - 0x80000000)}]
}

puts ">>> Connecting to hw_server..."
connect
after 500
if {$TARGET_ID ne ""} {
    # "targets <id>" not "target <id>": the singular alias exists only in xsct,
    # and 2026.1 ships xsdb instead. "targets" works in both.
    targets $TARGET_ID
} else {
    # The jtag_axi core does enumerate under the debug hub, but its name is not
    # the same across releases: 2026.1's hw_server calls it "JTAG2AXI", older
    # tools used an "*AXI*Master*" form. Try the specific names, then any AXI
    # target, and report what was actually on the chain if none of them hit.
    set tgt_err ""
    set tgt_found 0
    foreach flt {{name =~ "*JTAG2AXI*"} {name =~ "*AXI*Master*"} {name =~ "*AXI*"}} {
        if {![catch {targets -set -filter $flt} tgt_err]} { set tgt_found 1; break }
    }
    if {!$tgt_found} {
        puts "!!! $tgt_err"
        puts "!!! No JTAG-to-AXI master target found. Run 'targets' and set TARGET_ID."
        return
    }
}
after 200

foreach {name base} [list imem $IMEM_BASE dmem $DMEM_BASE] {
    mwr $base 0xDEADBEEF
    if {[mrd -value $base] != 0xDEADBEEF} {
        puts "!!! BUS ERROR on $name -- is the board programmed with hls_soc_wrapper.bit?"
        return
    }
}
puts ">>> Bus OK (imem + dmem)"

# ---- Confirm which core is actually loaded ----
set cid [expr {[mrd -value $REG_CORE_ID] & 0xFFFFFFFF}]
if {$cid != $EXPECT_CORE_ID} {
    puts [format "!!! Core ID mismatch: board reports 0x%08X, expected 0x%08X." $cid $EXPECT_CORE_ID]
    puts "!!!   0xC0DE0001 = pipelined   0xC0DE0002 = algorithmic   0xC0DE0003 = ii1"
    puts "!!! Program the right bitstream, or set EXPECT_CORE_ID to match."
    return
}
puts [format ">>> Core ID 0x%08X confirmed" $cid]
puts ""

set results {}
foreach bm $BENCHMARKS {
    set bin [file join $HERE $bm.bin]
    set sym [file join $HERE ${bm}_syms.tcl]
    if {![file exists $bin]} {
        puts [format "%-12s SKIP (no %s)" $bm $bin]
        lappend results [list $bm SKIP 0 0]
        continue
    }
    # Per-benchmark: the result globals sit after a different amount of .data.
    source $sym

    mwr $REG_MAXCYC  0xFFFFFFFF
    mwr $REG_ENTRYPC $ENTRY_PC
    mwr $REG_DTBADDR 0x00000000

    load_bin $bin $IMEM_BASE
    load_bin $bin $DMEM_BASE
    after 100
    mwr [riscv_to_dmem $TOHOST_RV] 0x00000000

    mwr $REG_ARM 0x0
    after 50
    mwr $REG_ARM 0x1
    after 50
    mwr $REG_APCTRL 0x1

    set done 0
    set tohost_addr [riscv_to_dmem $TOHOST_RV]
    for {set i 0} {$i < 240} {incr i} {
        if {[mrd -value $tohost_addr] != 0} { set done 1; break }
        after 500
    }

    if {!$done} {
        puts [format "%-12s TIMEOUT  (true cycles so far %d)" $bm [mrd -value $GPIO_CYC_LO]]
        lappend results [list $bm TIMEOUT 0 0]
        continue
    }

    set lo  [mrd -value $GPIO_CYC_LO]
    set hi  [mrd -value $GPIO_CYC_HI]
    set cyc [expr {(wide($hi) << 32) | (wide($lo) & 0xFFFFFFFF)}]
    set th  [mrd -value $tohost_addr]
    set code [expr {$th >> 1}]
    # Two scopes: bm_instret is the setStats(1)..setStats(0) kernel only, while
    # the cycle counter spans the whole program. CPI must use the total.
    set instret  [mrd -value [riscv_to_dmem $BM_INSTRET_ADDR]]
    set instotal [mrd -value [riscv_to_dmem $BM_INSTRET_TOTAL_ADDR]]
    set idealized [mrd -value $REG_CYCLES]

    if {$code == 0} {
        set verdict PASS
    } elseif {$code == 255} {
        set verdict [format "TRAP mcause=0x%08X mepc=0x%08X" \
                        [mrd -value [riscv_to_dmem $TRAP_MCAUSE_ADDR]] \
                        [mrd -value [riscv_to_dmem $TRAP_MEPC_ADDR]]]
    } else {
        set verdict "FAIL (first mismatch at element $code)"
    }

    puts [format "%-12s %-10s cycles=%-9d instr=%-9d CPI=%.2f  (kernel instr %d, idealized %d, %.2fx)" \
              $bm $verdict $cyc $instotal \
              [expr {$instotal > 0 ? $cyc / double($instotal) : 0.0}] $instret $idealized \
              [expr {$idealized > 0 ? $cyc / double($idealized) : 0.0}]]
    lappend results [list $bm $verdict $cyc $instotal $instret]
}

puts ""
puts "=============================================================="
puts [format "%-12s %-8s %12s %12s %8s %12s" BENCHMARK RESULT CYCLES INSTR CPI KERNEL_INSTR]
puts "-----------------------------------------------------------------------------"
set pass 0
foreach r $results {
    lassign $r bm verdict cyc instotal instret
    if {$verdict eq "PASS"} { incr pass }
    puts [format "%-12s %-8s %12s %12s %8s %12s" $bm [lindex $verdict 0] $cyc $instotal \
              [expr {$instotal > 0 ? [format %.2f [expr {$cyc / double($instotal)}]] : "-"}] \
              $instret]
}
puts "--------------------------------------------------------------"
puts [format ">>> %d / %d passed, core clock %d MHz" $pass [llength $results] $CORE_CLOCK_MHZ]
puts "=============================================================="
