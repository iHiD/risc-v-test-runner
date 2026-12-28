.text
.globl solution

solution:
        addi    sp, sp, -16
        sw      ra, 12(sp)
        call    move
        call    read_nothing
        lw      ra, 12(sp)
        addi    sp, sp, 16
        ret

read_nothing:
        li      a0, 0
        lw      a1, 0(a0)
        ret
