# Memory sweep with the core held in reset (fresh bitstream => core_run_q = 0).
# Each address is written with its own address as the data, so if the decode
# aliases, the read-back tells us which address it actually landed on.

proc h {v} { return [format 0x%08X [expr {$v & 0xFFFFFFFF}]] }

connect
after 300
set found 0
foreach flt {{name =~ "*JTAG2AXI*"} {name =~ "*AXI*Master*"} {name =~ "*AXI*"}} {
    if {![catch {targets -set -filter $flt} e]} { set found 1; break }
}
if {!$found} { puts "!!! no AXI target: $e"; return }

set CTRL 0x40000000
puts "---- state immediately after programming (nothing written yet) ----"
puts "  ID     [h [mrd -value [expr {$CTRL+0x00}]]]"
puts "  CTRL   [h [mrd -value [expr {$CTRL+0x04}]]]   bit0 = core_run  (expect 0)"
puts "  STATUS [h [mrd -value [expr {$CTRL+0x08}]]]   bit0 = core_active (expect 0)"
set c1 [mrd -value [expr {$CTRL+0x10}]]
after 1000
set c2 [mrd -value [expr {$CTRL+0x10}]]
puts "  CYCLES [h $c1] -> [h $c2]  (should NOT advance with core in reset)"

set addrs {
    0x80000000 0x80000100 0x80001000 0x80004000 0x80008000 0x8000C000
    0x80010000 0x80018000 0x80020000 0x80020080 0x80030000 0x8003F000
    0x8003FFFC 0x80040000 0x80080000
}

puts ""
puts "---- phase 1: write addr-as-data to every address ----"
foreach a $addrs { mwr $a [expr {$a & 0xFFFFFFFF}] }
after 200

puts "---- phase 2: read every address back ----"
set bad 0
foreach a $addrs {
    set rb [expr {[mrd -value $a] & 0xFFFFFFFF}]
    set want [expr {$a & 0xFFFFFFFF}]
    if {$rb == $want} {
        puts "  [h $a]  OK"
    } else {
        incr bad
        set note ""
        foreach b $addrs { if {$rb == ($b & 0xFFFFFFFF)} { set note "  <-- holds the value written to [h $b]" } }
        puts "  [h $a]  MISMATCH  read [h $rb]$note"
    }
}
puts ""
puts ">>> $bad of [llength $addrs] addresses did not hold their own value."
puts ">>> done."
