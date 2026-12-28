// bin/build-program.sh builds the program with -include worlds_stdout.h.
// In the student's assembly, `call puts` then calls __worlds_puts in program-support/worlds_stdout.c,
// which sends what it prints to the caller with the line of the call.
// The C files of the program are built with the same -include, so the names are only changed in assembly.
#ifdef __ASSEMBLER__
#define printf __worlds_printf
#define puts __worlds_puts
#define putchar __worlds_putchar
#define write __worlds_write
#endif
