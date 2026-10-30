# Prediction: the HLS fabric is held in reset unless CPU_RESET is HELD DOWN.
# Probe once per second for 45 s and report every state change.

proc h {v} { return [format 0x%08X [expr {$v & 0xFFFFFFFF}]] }

connect
after 400
foreach flt {{name =~ "*JTAG2AXI*"} {name =~ "*AXI*Master*"} {name =~ "*AXI*"}} {
    if {![catch {targets -set -filter $flt}]} { break }
}

puts "Probing for 45 s. HOLD the CPU_RESET button down for ~15 s, then release."
puts "(button is SW9/CPU_RESET on the KCU116)"
puts ""
puts "  time   ap_ctrl     imem write/read      verdict"
puts "  -----  ----------  -------------------  -------------------------"

for {set i 0} {$i < 45} {incr i} {
    set ap "----------"
    set alive 0
    catch { set ap [h [mrd -value 0x40000000]] }
    if {![catch {
        mwr 0x80000010 0xC0FFEE01
        set r [expr {[mrd -value 0x80000010] & 0xFFFFFFFF}]
    }]} {
        if {$r == 0xC0FFEE01} { set alive 1 }
    }
    puts [format "  %4ds  %s  %s  %s" $i $ap \
              [expr {$alive ? "0xC0FFEE01 read back" : "reads 0x00000000   "}] \
              [expr {$alive ? "*** FABRIC IS ALIVE ***" : "held in reset"}]]
    after 1000
}
puts ">>> done."
