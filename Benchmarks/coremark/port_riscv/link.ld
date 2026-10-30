/*
 * Linker script for CoreMark on the Pipelined HLS RISC-V softcore.
 *
 * Reproduces the riscv-tests "p" memory layout that the core is verified
 * against:
 *   .text.init  @ 0x80000000  (reset vector / crt0)
 *   .tohost     @ 0x80001000  (tohost @ ...000, fromhost @ ...040)
 *   .text       @ 0x80002000  (and everything after)
 *
 * DRAM is 0x80000000 .. 0x88000000 (128 MB) in the testbench model.
 */
OUTPUT_ARCH("riscv")
ENTRY(_start)

SECTIONS
{
  . = 0x80000000;

  .text.init : { *(.text.init) }

  /* tohost / fromhost at the fixed address the core hard-codes. */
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

  /* Top of the 256 KB on-chip RAM, less a guard word.
   *
   * This was 0x80000000 + 0x02000000 (32 MB up), from when the memory model was
   * 128 MB of DRAM. On the current cores that address is outside the RAM
   * entirely and only worked because every core truncates the address to the
   * BRAM's 16-bit port, aliasing it back to the top of the 256 KB region. It
   * happened to land clear of the ~36 KB image, but that was luck -- and it
   * made HLS C-simulation disagree with hardware, since in csim the
   * out-of-range guard is active, so stores above RAM_SIZE are dropped and
   * loads return 0.
   *
   * All three cores now use 256 KB (65536 words), so name the address. */
  _stack_top = 0x8003FFF0;

  /DISCARD/ : { *(.comment) *(.note.*) *(.eh_frame) *(.riscv.attributes) }
}
