# crt0.S -- bare-metal startup for the riscv-tests benchmarks.
#
# Replaces riscv-tests' own crt.S, which cannot be used here: it prints results
# through a 16550 UART at 0x10000000 and polls the transmitter-ready bit before
# every character. Neither of the cores under test has that UART, and the HLS
# core physically cannot reach it -- its dmem port is a 16-bit word index, so
# 0x10000000 truncates to dmem word 0. The benchmarks would spin forever.
#
# Nothing is printed now. Each benchmark's main() returns verify()'s result,
# which becomes the exit code, so pass/fail is read straight off tohost.
#
# One image boots on both cores:
#   * the HLS softcore starts at the ELF entry, 0x80000000;
#   * Ibex starts at {boot_addr_i[31:8], 8'h80}. The SoC points that at a
#     scratch page and the loader plants a jump to 0x80000000 there, so this
#     second entry is belt and braces -- it also lets Ibex boot the image with
#     boot_addr_i = 0x80000000 and no trampoline at all.
# Both entries are one jump to the same code, so neither core gets a head start.

    .section .text.init,"ax",@progbits
    .globl _start
    .type  _start,@function
_start:
    j       _boot

    .org    0x80
    .globl  _start_ibex
    .type   _start_ibex,@function
_start_ibex:
    j       _boot
    .size _start_ibex, . - _start_ibex

_boot:
    .option push
    .option norelax
    la      gp, __global_pointer$
    .option pop

    la      sp, _stack_top

    # Point mtvec at the trap handler in direct mode (low bits zero) so both
    # cores land on the same address. Without it, a fault on Ibex returns to
    # 0x80000000 and silently restarts the benchmark.
    la      t0, _trap
    csrw    mtvec, t0

    # Zero .bss / .sbss -- the benchmarks rely on it.
    la      t0, _bss_start
    la      t1, _bss_end
1:
    bgeu    t0, t1, 2f
    sw      zero, 0(t0)
    addi    t0, t0, 4
    j       1b
2:
    # riscv-tests mains take (argc, argv) and ignore them.
    li      a0, 0
    li      a1, 0
    call    main

    # main() returns verify()'s result: 0 = pass, otherwise the 1-based index
    # of the first mismatch.
    call    bm_exit
3:
    j       3b
    .size _start, . - _start

# --------------------------------------------------------------------------
# Trap handler. Records mcause/mepc where the host can read them, then ends the
# run with exit code 255 so a fault is a distinct result rather than a hang.
# --------------------------------------------------------------------------
    .globl _trap
    .type  _trap,@function
_trap:
    la      sp, _stack_top          # the fault may have been a bad stack
    csrr    t0, mcause
    la      t1, trap_mcause
    sw      t0, 0(t1)
    csrr    t0, mepc
    la      t1, trap_mepc
    sw      t0, 0(t1)
    li      a0, 255
    call    bm_exit
4:
    j       4b
    .size _trap, . - _trap
