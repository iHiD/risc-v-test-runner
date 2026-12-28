// Linked into every program that bin/build-program.sh builds.
// If the program crashes, this writes what happened to the file named by PROGRAM_CRASH_REPORT,
// and bin/run-program.sh turns the report into error events for the caller.
//
// The report has one fact on each line:
//   signal SIGSEGV
//   message Segmentation fault at address 0x0
//   line 16      (the traced line that was running, when the program traces its lines)
//   pc 14        (the line of main.S of the instruction that crashed)
//   ra 8         (the line of main.S of the last call, from the return address in ra)
//   stack 8      (the line of main.S of a word on the stack that could be a return address)
//
// Addresses outside main.S, such as an instruction in the C library, are left out.
// bin/program-errors.sh reads the stack's lines only if no other line is in main.S,
// for example after a bad pointer passed to puts crashes inside the C library.

#define _GNU_SOURCE

#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

// From program-support/worlds_lines.c.
int __worlds_line_at(uintptr_t address);

// When the program traces its lines, these come from the tracer.
extern int __worlds_current_line __attribute__((weak));
extern void __worlds_trace_flush(void) __attribute__((weak));

static int report = -1;
static char alternate_stack[65536];
// Writing a word into this pipe tells whether it can be read, without a second crash.
static int probe[2] = {-1, -1};

static const struct {
   int number;
   const char *name;
   const char *message;
} signals[] = {
   {SIGSEGV, "SIGSEGV", "Segmentation fault"},
   {SIGBUS, "SIGBUS", "Bus error"},
   {SIGILL, "SIGILL", "Illegal instruction"},
   {SIGTRAP, "SIGTRAP", "Trace or breakpoint trap"},
   {SIGFPE, "SIGFPE", "Floating point exception"},
};

static void put(const char *text)
{
   size_t length = strlen(text);
   while (length > 0) {
      ssize_t written = write(report, text, length);
      if (written <= 0)
         return;
      text += written;
      length -= (size_t)written;
   }
}

static void put_line(const char *name, int line)
{
   char text[64];
   if (line <= 0)
      return;
   snprintf(text, sizeof text, "%s %d\n", name, line);
   put(text);
}

static int readable(const void *address, size_t size)
{
   char copy[16];
   if (probe[0] < 0 || write(probe[1], address, size) != (ssize_t)size)
      return 0;
   return read(probe[0], copy, size) == (ssize_t)size;
}

// Whether the instruction before an address is a call that set ra: jal or jalr, or their compressed forms.
// A pointer to a function, such as the one to main that the C library keeps on the stack, is not.
static int after_call(uintptr_t address)
{
   uint32_t instruction;
   uint16_t half;
   if (readable((const void *)(address - 4), 4)) {
      memcpy(&instruction, (const void *)(address - 4), 4);
      if ((instruction >> 7 & 31) == 1 && ((instruction & 0x7f) == 0x6f || (instruction & 0x707f) == 0x67))
         return 1;
   }
   if (!readable((const void *)(address - 2), 2))
      return 0;
   memcpy(&half, (const void *)(address - 2), 2);
   return ((half & 0xf07f) == 0x9002 && (half >> 7 & 31) != 0) || (half & 0xe003) == 0x2001;
}

// A return address is the instruction after a call, so the byte before it is inside the call.
static void put_stack(uintptr_t sp)
{
   int found = 0;
   for (uintptr_t *word = (uintptr_t *)sp; found < 32 && word < (uintptr_t *)sp + 1024; word++) {
      if (!readable(word, sizeof *word))
         return;
      if (*word > 4 && *word % 2 == 0 && after_call(*word)) {
         int line = __worlds_line_at(*word - 1);
         if (line > 0) {
            put_line("stack", line);
            found++;
         }
      }
   }
}

static void on_crash(int number, siginfo_t *info, void *context)
{
   const ucontext_t *machine = context;
   const char *name = "signal", *message = "The program crashed";
   char text[160];

   if (__worlds_trace_flush)
      __worlds_trace_flush();

   for (size_t i = 0; i < sizeof signals / sizeof signals[0]; i++) {
      if (signals[i].number == number) {
         name = signals[i].name;
         message = signals[i].message;
      }
   }
   snprintf(text, sizeof text, "signal %s\n", name);
   put(text);
   if (number == SIGSEGV || number == SIGBUS)
      snprintf(text, sizeof text, "message %s at address 0x%lx\n", message, (unsigned long)info->si_addr);
   else
      snprintf(text, sizeof text, "message %s\n", message);
   put(text);
   if (&__worlds_current_line && __worlds_current_line > 0)
      put_line("line", __worlds_current_line);

   // musl names the saved registers by number: pc is 0, ra is 1 and sp is 2.
   uintptr_t pc = machine->uc_mcontext.__gregs[0];
   uintptr_t ra = machine->uc_mcontext.__gregs[1];
   uintptr_t sp = machine->uc_mcontext.__gregs[2];
   put_line("pc", __worlds_line_at(pc));
   if (ra > 1)
      put_line("ra", __worlds_line_at(ra - 1));
   put_stack(sp);
   _exit(128 + number);
}

__attribute__((constructor)) static void catch_crashes(void)
{
   const char *path = getenv("PROGRAM_CRASH_REPORT");
   if (!path || (report = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC)) < 0)
      return;

   if (pipe2(probe, O_CLOEXEC | O_NONBLOCK) < 0)
      probe[0] = probe[1] = -1;

   // A crash from a stack that has run out needs a stack of its own.
   stack_t stack = {.ss_sp = alternate_stack, .ss_size = sizeof alternate_stack};
   sigaltstack(&stack, NULL);

   struct sigaction action;
   memset(&action, 0, sizeof action);
   action.sa_sigaction = on_crash;
   action.sa_flags = SA_SIGINFO | SA_ONSTACK;
   sigemptyset(&action.sa_mask);
   for (size_t i = 0; i < sizeof signals / sizeof signals[0]; i++)
      sigaction(signals[i].number, &action, NULL);
}
