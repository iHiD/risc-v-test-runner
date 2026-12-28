.text
.globl solution

/* The assembler stops reading at .end, so the traced copy loses the tables that come after it. */
solution:
        addi    sp, sp, -16
        sw      ra, 12(sp)
        call    move
        lw      ra, 12(sp)
        addi    sp, sp, 16
        ret
.end
