.data
counter:  .word 0
pair:     .half 1, 2

.text
.globl solution

/* solution walks until it can't move,
   counting its steps. */
solution:
        addi    sp, sp, -16
        sw      ra, 12(sp)
        sw      s0, 8(sp)
        li      s0, 0
loop:   call    can_move
        beqz    a0, done
        call    move
        mv      a0, s0
        call    double          # a0 is twice s0
        addi    s0, s0, 1
        li      t1, 3; blt s0, t1, loop
done:
        la      t0, counter
        sw      s0, 0(t0)
        li      t2, 5
        sh      t2, 6(t0)
        lw      s0, 8(sp)
        lw      ra, 12(sp)
        addi    sp, sp, 16
        ret

double:
        add     a0, a0, a0
        ret
