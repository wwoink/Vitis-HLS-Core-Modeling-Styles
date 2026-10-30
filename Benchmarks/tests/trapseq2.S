# trapseq.S -- does the instruction after a trapping ECALL, or after MRET, commit?
# A wrong-path CSR instruction must not change CSR state either.
# RISC-V: neither may execute on the trap/return path. ECALL's successor runs
# exactly once, after the handler returns to mepc + 4; MRET's successor never runs.
    .text
    .globl trapseq
trapseq:
    csrr    t3, mtvec           # keep crt0's handler
    la      t0, tq_handler
    csrw    mtvec, t0
    li      a5, 0
    li      a6, 0
    csrw    mscratch, zero
    li      t6, 1
    ecall
    addi    a5, a5, 1           # must run once (after return), never on the trap path
    ecall
    csrrs   t5, mscratch, t6    # CSR side effect: must run once, so t5 (old value) = 0
    nop
    nop
    csrw    mtvec, t3
    # a0 = 0 pass, 1 = ECALL successor count wrong, 2 = MRET successor ran
    li      a0, 0
    li      t0, 1
    beq     a5, t0, 1f
    li      a0, 1
    ret
1:  beqz    a6, 2f
    li      a0, 2
    ret
2:  beqz    t5, 3f
    li      a0, 3               # 3 = wrong-path CSR write happened
3:  ret

    .align 8                    # Ibex: vectored mtvec only, base low byte ignored
tq_handler:
    csrr    t0, mepc
    addi    t0, t0, 4
    csrw    mepc, t0
    mret
    addi    a6, a6, 1           # must never run
    addi    a6, a6, 1
    j       tq_handler
