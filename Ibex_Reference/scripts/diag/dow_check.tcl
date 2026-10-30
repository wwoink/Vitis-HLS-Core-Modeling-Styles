# Does `dow -data` actually land? Load coremark.bin, then compare what is in RAM
# against the file. Core is held in reset throughout, so nothing else can touch
# memory and every read is trustworthy.

# The image is resolved relative to THIS script, like every runner does, so the
# bundle works from wherever it is unpacked. It used to be hardcoded to
# C:/lab_bundle/coremark.bin, which had to be edited by hand on each transfer.
set HERE [file normalize [file dirname [info script]]]
set CM   [file join [file dirname [file dirname $HERE]] coremark coremark.bin]
if {![file exists $CM]} {
    puts "!!! coremark.bin not found at $CM"
    puts "    run this from the bundle: xsdb scripts/diag/dow_check.tcl"
    exit 1
}

proc h {v} { return [format 0x%08X [expr {$v & 0xFFFFFFFF}]] }

connect
after 300
foreach flt {{name =~ "*JTAG2AXI*"} {name =~ "*AXI*Master*"} {name =~ "*AXI*"}} {
    if {![catch {targets -set -filter $flt}]} { break }
}

set CTRL 0x40000000
mwr [expr {$CTRL + 0x04}] 0x0
after 200
puts "core held in reset: STATUS [h [mrd -value [expr {$CTRL + 0x08}]]]"

# Read the golden image out of the file.
set f [open $CM rb]
fconfigure $f -translation binary
set data [read $f]
close $f
binary scan $data iu* golden
set nwords [llength $golden]
puts "coremark.bin: [string length $data] bytes = $nwords words"

# Poison a few spots first so "unchanged" is distinguishable from "written".
foreach off {0 4 1024 4096 16384 32768} { mwr [expr {0x80000000 + $off}] 0xEEEEEEEE }

puts ""
puts "---- dow -data coremark.bin 0x80000000 ----"
set t0 [clock milliseconds]
dow -data $CM 0x80000000
set t1 [clock milliseconds]
puts "   dow returned in [expr {$t1 - $t0}] ms"
after 500

puts ""
puts "---- verify: 60 words sampled across the image ----"
set bad 0
set checked 0
set first_bad -1
for {set i 0} {$i < $nwords} {incr i [expr {$nwords / 60 + 1}]} {
    set a [expr {0x80000000 + $i * 4}]
    set got [expr {[mrd -value $a] & 0xFFFFFFFF}]
    set want [expr {[lindex $golden $i] & 0xFFFFFFFF}]
    incr checked
    if {$got != $want} {
        incr bad
        if {$first_bad < 0} { set first_bad $i }
        if {$bad <= 12} { puts "   word $i  [h $a]  got [h $got]  want [h $want]" }
    }
}
puts ""
puts ">>> $bad of $checked sampled words are WRONG after dow."
if {$first_bad >= 0} {
    puts ">>> first wrong sample at word $first_bad (byte offset [expr {$first_bad * 4}])"
}

puts ""
puts "---- how far does the good region extend? (first 512 words, one by one) ----"
set firstmiss -1
for {set i 0} {$i < 512 && $i < $nwords} {incr i} {
    set got [expr {[mrd -value [expr {0x80000000 + $i*4}]] & 0xFFFFFFFF}]
    if {$got != [expr {[lindex $golden $i] & 0xFFFFFFFF}]} { set firstmiss $i; break }
}
if {$firstmiss < 0} {
    puts "   words 0-511 all correct"
} else {
    puts "   first mismatch at word $firstmiss (byte offset [expr {$firstmiss*4}])"
}
puts ">>> done."
