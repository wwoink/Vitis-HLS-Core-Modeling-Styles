# crt0.S -- minimal bare-metal startup for CoreMark.
# Lives in .text.init so the linker places it at the 0x80000000 reset vector.
#
# One image boots on both cores under comparison:
#
#   * the HLS softcore starts at the ELF entry point, 0x80000000;
#   * Ibex starts at {boot_addr_i[31:8], 8'h80} = 0x80000080 -- its reset vector
#     is fixed at boot address + 0x80 (see ibex_if_stage.sv, PC_BOOT).
#
# Both entry points are a single jump to the same startup code, so neither core
# gets an instruction-count head start.

    .section .text.init,"ax",@progbits
    .globl _start
    .type  _start,@function
_start:
    j       _boot

    # Ibex reset vector. The fill between here and _start is never executed.
    .org    0x80
    .globl  _start_ibex
    .type   _start_ibex,@function
_start_ibex:
    j       _boot
    .size _start_ibex, . - _start_ibex

_boot:
    # Set up the global pointer (relaxation must be disabled around this).
    .option push
    .option norelax
    la      gp, __global_pointer$
    .option pop

    # Set up the stack pointer.
    la      sp, _stack_top

    # Point mtvec at the trap handler below, in direct mode (low bits zero) so
    # both cores land on the same address. Without this, Ibex's reset value of
    # mtvec sends a fault back to 0x80000000 and the benchmark silently
    # restarts instead of reporting anything.
    la      t0, _trap
    csrw    mtvec, t0

    # Zero the .bss / .sbss region.
    la      t0, _bss_start
    la      t1, _bss_end
1:
    bgeu    t0, t1, 2f
    sw      zero, 0(t0)
    addi    t0, t0, 4
    j       1b
2:
    # Run CoreMark.  main() takes no args (MAIN_HAS_NOARGC=1).
    call    main

    # Report completion through tohost (exit code 0 = ran to completion;
    # functional correctness is read from the captured console buffer).
    li      a0, 0
    call    coremark_exit

3:  # coremark_exit does not return; guard anyway.
    j       3b
    .size _start, . - _start

# --------------------------------------------------------------------------
# Trap handler. Records mcause/mepc where the host can read them back, then
# ends the run with exit code 255 so a fault shows up as a distinct result
# instead of a hang that only looks like a timeout.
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
    call    coremark_exit
4:
    j       4b
    .size _trap, . - _trap
