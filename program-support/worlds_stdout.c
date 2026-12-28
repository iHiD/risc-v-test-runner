// Linked into every program that bin/build-program.sh builds, which builds with -include worlds_stdout.h.
// So when the student's code runs `call puts`, it calls __worlds_puts here.
// Each print to stdout is sent to the caller as @stdout_written, with its line and its text,
// on the pipe that carries the program's calls. Each event is written straight away,
// and exec_interop flushes each call, so the caller reads prints and calls in the order they happened.
// Prints to other files, and every print when there is no pipe, go where they always went.

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// From program-support/worlds_lines.c.
int __worlds_line_at(uintptr_t address);

// When the program traces its lines, the tracer knows which line is running.
extern int __worlds_current_line __attribute__((weak));

static int calls = -2;

static int pipe_for(int fd)
{
   if (fd != STDOUT_FILENO)
      return -1;
   if (calls == -2) {
      const char *path = getenv("INTEROP_CALLS");
      calls = path ? open(path, O_WRONLY | O_CLOEXEC) : -1;
   }
   return calls;
}

// The line is 0 when it isn't known, for example for a jump to puts (`tail puts`),
// whose return address belongs to whatever called solution.
// The return address is the instruction after the call, so the byte before it is inside the call.
static int caller_line(void *return_address)
{
   if (&__worlds_current_line && __worlds_current_line > 0)
      return __worlds_current_line;
   if (!return_address)
      return 0;
   return __worlds_line_at((uintptr_t)return_address - 1);
}

static void write_all(int fd, const char *data, size_t length)
{
   while (length > 0) {
      ssize_t written = write(fd, data, length);
      if (written < 0 && errno == EINTR)
         continue;
      if (written <= 0)
         return;
      data += written;
      length -= (size_t)written;
   }
}

// A line of 0 is sent as an empty field.
static void send(int fd, int line, const char *text, size_t length)
{
   char start[48];
   size_t size = line > 0 ? (size_t)snprintf(start, sizeof start, "@stdout_written\t%d\t", line)
                          : (size_t)snprintf(start, sizeof start, "@stdout_written\t\t");
   // Each character becomes at most two, and the event ends with a new line.
   char *event = malloc(size + 2 * length + 1);
   if (!event)
      return;
   memcpy(event, start, size);
   for (size_t i = 0; i < length; i++) {
      char c = text[i];
      switch (c) {
      case '\t': event[size++] = '\\'; event[size++] = 't'; break;
      case '\n': event[size++] = '\\'; event[size++] = 'n'; break;
      case '\r': event[size++] = '\\'; event[size++] = 'r'; break;
      case '\\': event[size++] = '\\'; event[size++] = '\\'; break;
      default: event[size++] = c;
      }
   }
   event[size++] = '\n';
   write_all(fd, event, size);
   free(event);
}

int __worlds_printf(const char *format, ...)
{
   va_list args;
   int fd = pipe_for(STDOUT_FILENO);
   int length;

   va_start(args, format);
   if (fd < 0) {
      length = vprintf(format, args);
      va_end(args);
      return length;
   }
   char *text = NULL;
   length = vasprintf(&text, format, args);
   va_end(args);
   if (length < 0)
      return length;
   // Anything the program printed to stdout before goes first.
   fflush(stdout);
   send(fd, caller_line(__builtin_return_address(0)), text, (size_t)length);
   free(text);
   return length;
}

int __worlds_puts(const char *text)
{
   int fd = pipe_for(STDOUT_FILENO);
   if (fd < 0)
      return puts(text);

   size_t length = strlen(text);
   char *line = malloc(length + 1);
   if (!line)
      return EOF;
   memcpy(line, text, length);
   line[length] = '\n';
   fflush(stdout);
   send(fd, caller_line(__builtin_return_address(0)), line, length + 1);
   free(line);
   return (int)(length + 1);
}

int __worlds_putchar(int c)
{
   int fd = pipe_for(STDOUT_FILENO);
   if (fd < 0)
      return putchar(c);

   char character = (char)c;
   fflush(stdout);
   send(fd, caller_line(__builtin_return_address(0)), &character, 1);
   return (unsigned char)c;
}

ssize_t __worlds_write(int fd, const void *data, size_t length)
{
   int calls_fd = pipe_for(fd);
   if (calls_fd < 0)
      return write(fd, data, length);

   fflush(stdout);
   send(calls_fd, caller_line(__builtin_return_address(0)), data, length);
   return (ssize_t)length;
}
