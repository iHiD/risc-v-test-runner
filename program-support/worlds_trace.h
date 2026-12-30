// bin/build-program.sh builds the traced copy of main.S with -include worlds_trace.h.
// bin/trace_lines.awk puts `__worlds_line <line>;` in front of each instruction in that copy, on the same line.
// The macro saves ra and a0 below sp, calls __worlds_trace_entry with the line in a0, and puts them back,
// so the student's code sees every register as it left it.
// It uses the 16 bytes below sp while it runs.
// The C files of the program are built with the same -include, so the macro is only defined for assembly.
#ifdef __ASSEMBLER__
.macro __worlds_line line
        addi    sp, sp, -16
        sw      ra, 12(sp)
        sw      a0, 8(sp)
        li      a0, \line
        call    __worlds_trace_entry
        lw      a0, 8(sp)
        lw      ra, 12(sp)
        addi    sp, sp, 16
.endm
#endif
