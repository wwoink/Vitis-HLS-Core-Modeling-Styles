# Minimal core-liveness test. No dow, no bursts -- every word is written with a
# single mwr and read back before the core is released.
#
# The program planted at 0x80000000:
#   80000000  00100293   addi t0, zero, 1        ; tohost value (exit code 0)
#   80000004  80001337   lui  t1, 0x80001        ; t1 = 0x80001000 (tohost)
#   80000008  00532023   sw   t0, 0(t1)          ; the HTIF write the SoC watches
#   8000000C  0000006F   j    .                  ; park
#
# If the SoC is healthy this finishes in microseconds: done latches, tohost
# reads 0x1, exit code 0.

proc h {v} { return [format 0x%08X [expr {$v & 0xFFFFFFFF}]] }

connect
after 300
set found 0
foreach flt {{name =~ "*JTAG2AXI*"} {name =~ "*AXI*Master*"} {name =~ "*AXI*"}} {
    if {![catch {targets -set -filter $flt} e]} { set found 1; break }
}
if {!$found} { puts "!!! no AXI target: $e"; return }

set CTRL   0x40000000
set R_CTRL [expr {$CTRL + 0x04}]
set R_STAT [expr {$CTRL + 0x08}]
set R_TOH  [expr {$CTRL + 0x0C}]
set R_CYC  [expr {$CTRL + 0x10}]

puts "---- 1. hold core in reset ----"
mwr $R_CTRL 0x0
after 200
puts "   CTRL [h [mrd -value $R_CTRL]]   STATUS [h [mrd -value $R_STAT]]  (want CTRL bit0 = 0)"

puts ""
puts "---- 2. write the program, one word at a time, verifying each ----"
set prog {
    0x80000000 0x00100293
    0x80000004 0x80001337
    0x80000008 0x00532023
    0x8000000C 0x0000006F
    0x80020080 0xF81DF06F
}
set bad 0
foreach {a v} $prog {
    mwr $a $v
    set rb [expr {[mrd -value $a] & 0xFFFFFFFF}]
    if {$rb == [expr {$v & 0xFFFFFFFF}]} {
        puts "   [h $a] = [h $rb]  OK"
    } else {
        incr bad
        puts "   [h $a] = [h $rb]  *** want [h $v] ***"
    }
}
if {$bad} { puts "!!! $bad word(s) did not stick -- stopping."; return }

puts ""
puts "---- 3. clear tohost, then release the core ----"
mwr 0x80001000 0x00000000
mwr 0x80001004 0x00000000
puts "   tohost in RAM before start: [h [mrd -value 0x80001000]]"
mwr $R_CTRL 0x2
mwr $R_CTRL 0x1
after 200

puts ""
puts "---- 4. result ----"
set done 0
for {set i 0} {$i < 20} {incr i} {
    set st [mrd -value $R_STAT]
    if {$st & 0x2} { set done 1; break }
    after 200
}
set st [mrd -value $R_STAT]
puts "   STATUS   [h $st]   (bit0 active, bit1 done, bit2 sleep)"
puts "   TOHOST   [h [mrd -value $R_TOH]]   (want 0x00000001 => exit code 0)"
puts "   CYCLES   [h [mrd -value $R_CYC]]"
if {$done} {
    puts ""
    puts ">>> CORE IS ALIVE: it fetched, executed and completed the HTIF write."
} else {
    puts ""
    puts ">>> done never latched. Core did not reach the store."
}
