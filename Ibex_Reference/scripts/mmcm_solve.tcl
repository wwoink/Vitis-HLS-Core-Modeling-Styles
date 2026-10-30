# mmcm_solve.tcl -- pick MMCME4 settings for an arbitrary core clock.
#
# The original design hardcoded a 1200 MHz VCO, which made CLKOUT0_DIVIDE_F =
# 1200/CoreMhz. That divider steps in 0.125 increments, so only frequencies of
# the form 9600/k were reachable: ... 120, 128, 150, 160, 192, 200 ... and
# nothing in between. 141 MHz, for instance, could not be built at all.
#
# Solving for the VCO as well as the divider opens that up: both CLKFBOUT_MULT_F
# and CLKOUT0_DIVIDE_F step by 0.125, and the VCO only has to land inside the
# part's 800-1600 MHz range. That yields 676 distinct frequencies between 125
# and 260 MHz, worst-case neighbour gap 1.8 MHz -- fine enough to binary-search
# for Fmax rather than sampling a handful of coarse points.
#
# Returns {ClkFbMultX8 ClkOut0DivX8 achieved_mhz}. Both are the real MMCM value
# times 8, so they pass through synth_design -generic as plain integers.

proc mmcm_solve {target_mhz {in_mhz 300.0} {vco_min 800.0} {vco_max 1600.0}} {
    set best_err 1e9
    set best {0 0 0}

    # CLKFBOUT_MULT_F: 2.000 .. 128.000 in 0.125 steps.
    for {set m8 16} {$m8 <= 1024} {incr m8} {
        set vco [expr {$in_mhz * $m8 / 8.0}]
        if {$vco < $vco_min || $vco > $vco_max} { continue }

        # Only the two dividers bracketing the ideal one can win, so there is no
        # need to walk the whole divider range for every multiplier.
        set d8_ideal [expr {$vco * 8.0 / $target_mhz}]
        foreach d8 [list [expr {int(floor($d8_ideal))}] [expr {int(ceil($d8_ideal))}]] {
            # CLKOUT0_DIVIDE_F: 1.000 .. 128.000 in 0.125 steps.
            if {$d8 < 8 || $d8 > 1024} { continue }
            set f   [expr {$vco * 8.0 / $d8}]
            set err [expr {abs($f - $target_mhz)}]
            if {$err < $best_err} {
                set best_err $err
                set best [list $m8 $d8 $f]
            }
        }
    }

    if {[lindex $best 0] == 0} {
        error "mmcm_solve: no MMCM setting reaches ${target_mhz} MHz from ${in_mhz} MHz"
    }
    return $best
}
