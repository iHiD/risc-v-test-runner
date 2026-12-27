.section .rodata
finished: .string "Finished"

.text
.globl solution

/* extern void solution(void); */
solution:
        addi    sp, sp, -16
        sw      ra, 12(sp)
        call    move
        call    can_move
        beqz    a0, .done
        call    turn_left
.done:
        la      a0, finished
        call    puts
        lw      ra, 12(sp)
        addi    sp, sp, 16
        ret
