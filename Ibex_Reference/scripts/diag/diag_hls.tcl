proc h {v} { return [format 0x%08X [expr {$v & 0xFFFFFFFF}]] }

connect
after 500
puts "---- targets on the chain ----"
puts [targets]
foreach flt {{name =~ "*JTAG2AXI*"} {name =~ "*AXI*Master*"} {name =~ "*AXI*"}} {
    if {![catch {targets -set -filter $flt}]} { puts "selected via: $flt"; break }
}

puts ""
puts "---- riscv_step s_axi_control @ 0x40000000 ----"
foreach {off name} {0x00 ap_ctrl 0x10 max_cycles 0x18 cycles_out 0x28 instret 0x38 entry_pc 0x40 dtb_addr} {
    puts "   +[format %02X $off] $name = [h [mrd -value [expr {0x40000000 + $off}]]]"
}
puts "   (ap_ctrl bit2 = ap_idle; expect 0x4 on a fresh bitstream)"

puts ""
puts "---- axi_gpio cycles @ 0x40010000 / arm gpio @ 0x40020000 ----"
puts "   gpio_cyc_lo 0x40010000 = [h [mrd -value 0x40010000]]"
puts "   gpio_cyc_hi 0x40010008 = [h [mrd -value 0x40010008]]"
puts "   arm         0x40020000 = [h [mrd -value 0x40020000]]"

puts ""
puts "---- memory windows: write 0xDEADBEEF, read back ----"
foreach {name a} {imem 0x80000000 imem+4 0x80000004 dmem 0xC0000000 dmem+4 0xC0000004} {
    if {[catch {
        mwr $a 0xDEADBEEF
        set rb [h [mrd -value $a]]
    } err]} {
        puts "   $name  [format %-12s $a]  ERROR: $err"
    } else {
        puts "   $name  [format %-12s $a]  reads $rb"
    }
}

puts ""
puts "---- second pattern, to distinguish 'stuck' from 'not written' ----"
foreach {name a} {imem 0x80000000 dmem 0xC0000000} {
    catch { mwr $a 0x12345678 }
    catch { puts "   $name $a now reads [h [mrd -value $a]]" }
}
puts ">>> done."
