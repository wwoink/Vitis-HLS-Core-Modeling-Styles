##############################################################################
# run_benchmarks_ibex.tcl -- run the rebuilt riscv-tests benchmarks on the Ibex
# SoC (KCU116, JTAG2AXI) and report true RTL cycles for each.
#
#   xsdb run_benchmarks_ibex.tcl
#
# Build the images first:
#   wsl make -C Benchmarks/rv32ui-p-benchmarks/port
#
# These are the rebuilt binaries from port/, NOT the prebuilt ones in the parent
# directory. Those print through a 16550 UART at 0x10000000 and poll it for
# transmitter-ready before every character; with no UART they spin forever.
#
# Pass/fail is the exit code: each benchmark's main() returns verify()'s result,
# so 0 means every output matched the reference. Nothing is printed by the
# benchmarks themselves and nothing needs to be.
##############################################################################

set HERE     [file dirname [file normalize [info script]]]
set PORT_DIR [file normalize [file join $HERE .. .. Benchmarks rv32ui-p-benchmarks port]]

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

set LOAD_ADDR   0x80000000
set TOHOST_ADDR 0x80001000

# Ibex boots at {boot_addr_i[31:8], 8'h80}. ibex_soc_pkg points boot_addr at a
# scratch page so a single jump planted here gets every image running from
# 0x80000000 -- including images whose own prologue occupies 0x80000080.
set TRAMPOLINE_ADDR 0x80020080

set CTRL_BASE   0x40000000
set REG_ID      [expr {$CTRL_BASE + 0x00}]
set REG_CTRL    [expr {$CTRL_BASE + 0x04}]
set REG_STATUS  [expr {$CTRL_BASE + 0x08}]
set REG_TOHOST  [expr {$CTRL_BASE + 0x0C}]
set REG_CYC_LO  [expr {$CTRL_BASE + 0x10}]
set REG_CYC_HI  [expr {$CTRL_BASE + 0x14}]
set SOC_ID      0x1BE00116

set CORE_CLOCK_MHZ 100
set TARGET_ID {}

# Encode `jal x0, target-pc`. RISC-V scrambles the J-immediate across the word.
proc jal_x0 {pc target} {
    set off [expr {$target - $pc}]
    set imm [expr {$off & 0x1FFFFF}]
    set b20 [expr {($imm >> 20) & 0x1}]
    set b10_1 [expr {($imm >> 1) & 0x3FF}]
    set b11 [expr {($imm >> 11) & 0x1}]
    set b19_12 [expr {($imm >> 12) & 0xFF}]
    return [expr {($b20 << 31) | ($b10_1 << 21) | ($b11 << 20) | ($b19_12 << 12) | 0x6F}]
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

mwr $LOAD_ADDR 0xDEADBEEF
if {[mrd -value $LOAD_ADDR] != 0xDEADBEEF} {
    puts "!!! BUS ERROR -- is the board programmed?"
    return
}
set id [mrd -value $REG_ID]
if {$id != $SOC_ID} {
    puts [format "!!! Unexpected SoC ID 0x%08X -- program build/ibex_soc_top.bit first." $id]
    return
}
puts ">>> Ibex SoC detected"

set trampoline [jal_x0 $TRAMPOLINE_ADDR 0x80000000]
puts [format ">>> Boot trampoline: %08X at 0x%08X" $trampoline $TRAMPOLINE_ADDR]
puts ""

set results {}
foreach bm $BENCHMARKS {
    set bin [file join $PORT_DIR $bm.bin]
    set sym [file join $PORT_DIR ${bm}_syms.tcl]
    if {![file exists $bin]} {
        puts [format "%-12s SKIP (no %s)" $bm $bin]
        lappend results [list $bm SKIP 0 0]
        continue
    }
    # These addresses differ per benchmark -- each build places the result
    # globals after a different amount of .data.
    source $sym

    mwr $REG_CTRL 0x0
    after 50
    load_bin $bin $LOAD_ADDR
    after 100
    mwr $TOHOST_ADDR      0x00000000
    mwr $TRAMPOLINE_ADDR  $trampoline

    mwr $REG_CTRL 0x2
    mwr $REG_CTRL 0x1

    set done 0
    for {set i 0} {$i < 120} {incr i} {
        if {[mrd -value $REG_STATUS] & 0x2} { set done 1; break }
        after 500
    }

    if {!$done} {
        puts [format "%-12s TIMEOUT  (cycles so far %d)" $bm [mrd -value $REG_CYC_LO]]
        lappend results [list $bm TIMEOUT 0 0]
        continue
    }

    set lo   [mrd -value $REG_CYC_LO]
    set hi   [mrd -value $REG_CYC_HI]
    set cyc  [expr {(wide($hi) << 32) | (wide($lo) & 0xFFFFFFFF)}]
    set th   [mrd -value $REG_TOHOST]
    set code [expr {$th >> 1}]
    # Two scopes: bm_instret is the setStats(1)..setStats(0) kernel only, while
    # the cycle counter spans the whole program. CPI must use the total, or the
    # ratio mixes spans -- that is what made memcpy look like 5.30 CPI when most
    # of its runtime is the untimed verify() pass.
    set instret  [mrd -value $BM_INSTRET_ADDR]
    set instotal [mrd -value $BM_INSTRET_TOTAL_ADDR]

    if {$code == 0} {
        set verdict PASS
    } elseif {$code == 255} {
        set verdict [format "TRAP mcause=0x%08X mepc=0x%08X" \
                        [mrd -value $TRAP_MCAUSE_ADDR] [mrd -value $TRAP_MEPC_ADDR]]
    } else {
        set verdict "FAIL (first mismatch at element $code)"
    }

    puts [format "%-12s %-10s cycles=%-9d instr=%-9d CPI=%.2f  (kernel instr %d)" \
              $bm $verdict $cyc $instotal \
              [expr {$instotal > 0 ? $cyc / double($instotal) : 0.0}] $instret]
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
