.text
.globl solution

/* puts reads a string from address 8, which isn't mapped. */
solution:
        addi    sp, sp, -16
        sw      ra, 12(sp)
        li      a0, 8
        call    puts
        lw      ra, 12(sp)
        addi    sp, sp, 16
        ret
