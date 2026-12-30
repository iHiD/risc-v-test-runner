.text
.globl solution

solution:
        .warning "the stack is not checked"
        addi    sp, sp, -16
        sw      ra, 12(sp)
        call    move
        lw      ra, 12(sp)
        addi    sp, sp, 16
        ret
