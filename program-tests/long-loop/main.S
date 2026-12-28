.text
.globl solution

solution:
        addi    sp, sp, -16
        sw      ra, 12(sp)
        sw      s0, 8(sp)
        li      s0, 0
again:  addi    s0, s0, 1
        li      t0, 4000
        blt     s0, t0, again
        call    move
        lw      s0, 8(sp)
        lw      ra, 12(sp)
        addi    sp, sp, 16
        ret
