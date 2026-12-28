.text
.globl solution

solution:
        addi    sp, sp, -16
        sw      ra, 12(sp)
        call    fly
        lw      ra, 12(sp)
        addi    sp, sp, 16
        ret
