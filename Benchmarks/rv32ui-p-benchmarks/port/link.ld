/*
 * Linker script for the riscv-tests benchmarks, bare-metal.
 *
 * Same layout as the CoreMark port so one memory map serves every program:
 *   .text.init  @ 0x80000000  (reset vector / crt0)
 *   .tohost     @ 0x80001000  (tohost @ ...000, fromhost @ ...040)
 *   .text       @ 0x80002000  (and everything after)
 *
 * Unlike the CoreMark script, _stack_top is placed explicitly inside the 256 KB
 * on-chip region rather than 32 MB past it. The old value only worked because
 * both cores truncate the address to the BRAM's 16-bit port, which also made
 * HLS C-simulation disagree with hardware. These are new binaries, so there is
 * no reason to inherit that.
 */
OUTPUT_ARCH("riscv")
ENTRY(_start)

SECTIONS
{
  . = 0x80000000;

  .text.init : { *(.text.init) }

  . = 0x80001000;
  .tohost : { *(.tohost) }

  . = 0x80002000;
  .text : {
    *(.text.startup)
    *(.text)
    *(.text.*)
  }

  .rodata : {
    *(.rodata)
    *(.rodata.*)
    *(.srodata)
    *(.srodata.*)
  }

  .data : {
    *(.data)
    *(.data.*)
    . = ALIGN(8);
    PROVIDE(__global_pointer$ = . + 0x800);
    *(.sdata)
    *(.sdata.*)
  }

  .bss (NOLOAD) : {
    . = ALIGN(4);
    _bss_start = .;
    *(.sbss)
    *(.sbss.*)
    *(.bss)
    *(.bss.*)
    *(COMMON)
    . = ALIGN(4);
    _bss_end = .;
  }

  . = ALIGN(16);
  _end = .;

  /* Top of the 256 KB on-chip RAM, less a guard word. Grows down towards _end,
     with ~200 KB of headroom -- far more than any of these benchmarks use. */
  _stack_top = 0x8003FFF0;

  /DISCARD/ : { *(.comment) *(.note.*) *(.eh_frame) *(.riscv.attributes) }
}
