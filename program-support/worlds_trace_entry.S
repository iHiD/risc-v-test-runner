// __worlds_line calls this with the line in a0, after pushing the student's ra and a0.
// It saves every register in a frame, calls __worlds_trace (in worlds_trace.c)
// with the line and the saved registers, and then puts everything back.
//
// The frame holds, from sp up:
//   0 to 124    x0 to x31 as the student's code had them
//   128 to 383  f0 to f31
//   384         fcsr
//   388         the return address into __worlds_line
// Above it are the 16 bytes that __worlds_line pushed, with the student's a0 at 8 and ra at 12.
//
// The C code of the program is built without the vector extension, so the vector registers are left alone.

        .equ    FRAME, 400

        .text
        .globl  __worlds_trace_entry
        .type   __worlds_trace_entry, @function
        .p2align 2
__worlds_trace_entry:
        addi    sp, sp, -FRAME
        // Once the tracer has stopped, the registers aren't saved, so long loops run faster.
        sw      x11, 44(sp)
        lla     x11, __worlds_tracing_stopped
        lw      x11, 0(x11)
        bnez    x11, .Lstopped

        sw      x1, 388(sp)
        .irp    n, 3, 4, 5, 6, 7, 8, 9, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
        sw      x\n, (\n * 4)(sp)
        .endr
        sw      x0, 0(sp)
        lw      t0, (FRAME + 12)(sp)
        sw      t0, 4(sp)
        addi    t0, sp, FRAME + 16
        sw      t0, 8(sp)
        lw      t0, (FRAME + 8)(sp)
        sw      t0, 40(sp)
        .irp    n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
        fsd     f\n, (128 + \n * 8)(sp)
        .endr
        frcsr   t0
        sw      t0, 384(sp)

        mv      a1, sp
        call    __worlds_trace

        lw      t0, 384(sp)
        fscsr   t0
        .irp    n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
        fld     f\n, (128 + \n * 8)(sp)
        .endr
        .irp    n, 3, 4, 5, 6, 7, 8, 9, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
        lw      x\n, (\n * 4)(sp)
        .endr
        lw      x1, 388(sp)
.Lstopped:
        lw      x11, 44(sp)
        addi    sp, sp, FRAME
        ret
        .size   __worlds_trace_entry, . - __worlds_trace_entry
