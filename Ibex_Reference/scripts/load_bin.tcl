##############################################################################
# load_bin.tcl -- reliable image loader for the KCU116 JTAG-to-AXI path.
#
# Replaces `dow -data`, which CANNOT be used on these designs: it hands
# hw_server the whole image as one Memory-set, only the first maximal AXI
# burst (256 beats = 1024 bytes) actually lands, and it returns success
# anyway. Measured 2026-08-21 on hardware: of 9067 words in coremark.bin,
# only words 0..255 arrived; the rest stayed zero. Every run built on `dow`
# was executing 1 KB of real code followed by 35 KB of zeros.
#
# So: write in chunks of at most one burst, and verify what landed.
#
#   load_bin <path> <base> ?chunk?
#
# Returns the number of words written. Errors if the image cannot be made to
# verify. Chunks that fail are rewritten one word at a time (always reliable,
# just slow) and re-checked, so a wrong guess about the burst boundary costs
# time, never correctness.
#
# IMPORTANT: the core must be idle. While it is running it wins arbitration on
# the RAM port and JTAG accesses are not trustworthy in either direction --
# hold it in reset (Ibex: write 0 to REG_CTRL) before calling this.
##############################################################################

# 256 words = 1024 bytes = the largest legal AXI4 burst.
set ::LOAD_CHUNK_WORDS 256

proc load_bin_words {path} {
    if {![file exists $path]} { error "load_bin: no such file: $path" }
    set f [open $path rb]
    fconfigure $f -translation binary
    set data [read $f]
    close $f
    # Pad to a whole number of words so the last chunk is well formed.
    set rem [expr {[string length $data] % 4}]
    if {$rem} { append data [string repeat "\x00" [expr {4 - $rem}]] }
    binary scan $data iu* words
    return $words
}

proc load_bin {path base {chunk 0}} {
    if {$chunk <= 0} { set chunk $::LOAD_CHUNK_WORDS }
    set words [load_bin_words $path]
    set n [llength $words]

    set repaired 0
    for {set i 0} {$i < $n} {incr i $chunk} {
        set last [expr {$i + $chunk - 1}]
        if {$last >= $n} { set last [expr {$n - 1}] }
        set cnt  [expr {$last - $i + 1}]
        set addr [expr {$base + $i * 4}]
        set want [lrange $words $i $last]

        if {$cnt == 1} {
            mwr $addr [lindex $want 0]
        } else {
            mwr $addr $want
        }

        # Read the chunk back and compare. Reads are burst-limited too, and
        # cnt is already <= one burst.
        set got [mrd -value $addr $cnt]
        if {![load_bin_same $got $want]} {
            # Fall back to single-word writes for this chunk.
            for {set k 0} {$k < $cnt} {incr k} {
                mwr [expr {$addr + $k * 4}] [lindex $want $k]
            }
            set got [mrd -value $addr $cnt]
            if {![load_bin_same $got $want]} {
                error [format "load_bin: chunk at 0x%08X (%d words) will not verify" $addr $cnt]
            }
            incr repaired
        }
    }
    if {$repaired} {
        puts [format "    (%d chunk(s) needed single-word rewrite)" $repaired]
    }
    return $n
}

proc load_bin_same {got want} {
    if {[llength $got] != [llength $want]} { return 0 }
    foreach g $got w $want {
        if {($g & 0xFFFFFFFF) != ($w & 0xFFFFFFFF)} { return 0 }
    }
    return 1
}

# Verify an already-loaded image against its file. Returns "" if identical,
# else a human-readable description of the first difference.
proc verify_bin {path base {chunk 0}} {
    if {$chunk <= 0} { set chunk $::LOAD_CHUNK_WORDS }
    set words [load_bin_words $path]
    set n [llength $words]
    for {set i 0} {$i < $n} {incr i $chunk} {
        set last [expr {$i + $chunk - 1}]
        if {$last >= $n} { set last [expr {$n - 1}] }
        set cnt  [expr {$last - $i + 1}]
        set addr [expr {$base + $i * 4}]
        set want [lrange $words $i $last]
        set got  [mrd -value $addr $cnt]
        for {set k 0} {$k < $cnt} {incr k} {
            set g [expr {[lindex $got $k] & 0xFFFFFFFF}]
            set w [expr {[lindex $want $k] & 0xFFFFFFFF}]
            if {$g != $w} {
                return [format "word %d at 0x%08X: got 0x%08X want 0x%08X" \
                            [expr {$i + $k}] [expr {$addr + $k*4}] $g $w]
            }
        }
    }
    return ""
}
