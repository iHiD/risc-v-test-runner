.section .rodata
one:      .string "one %d\n"
two:      .string "two\tlines\nand a back\\slash"
bang:     .string "!"
written:  .string "written\n"

.text
.globl solution

solution:
        addi    sp, sp, -16
        sw      ra, 12(sp)
        la      a0, one
        li      a1, 1
        call    printf
        la      a0, two
        call    puts
        li      a0, 'q'
        call    putchar
        call    move
        la      a0, bang
        call    puts
        li      a0, 1
        la      a1, written
        li      a2, 8
        call    write
        lw      ra, 12(sp)
        addi    sp, sp, 16
        ret
