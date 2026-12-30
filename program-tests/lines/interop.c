#define _GNU_SOURCE

#include "interop.h"

#include <elf.h>
#include <link.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern void solution(void);

static FILE *calls;
static FILE *replies;
static char *reply;
static size_t reply_size;

// One row of the program's line table: the instruction at this address came from this line.
// A row with end set closes a run of rows, and its address is one past the run's last instruction.
struct row {
   uint32_t address;
   int line;
   int end;
};

static struct row *rows;
static size_t row_count;
static int rows_loaded;

static void add_row(uint32_t address, int line, int end)
{
   static size_t capacity;

   if (row_count == capacity) {
      capacity = capacity ? capacity * 2 : 256;
      rows = realloc(rows, capacity * sizeof *rows);
      if (!rows) {
         row_count = capacity = 0;
         return;
      }
   }
   rows[row_count++] = (struct row){address, line, end};
}

static uint32_t read_uleb(const uint8_t **at, const uint8_t *end)
{
   uint32_t value = 0;
   int shift = 0;

   while (*at < end) {
      uint8_t byte = *(*at)++;
      if (shift < 32)
         value |= (uint32_t)(byte & 0x7f) << shift;
      shift += 7;
      if (!(byte & 0x80))
         break;
   }
   return value;
}

static int32_t read_sleb(const uint8_t **at, const uint8_t *end)
{
   uint32_t value = 0;
   int shift = 0;
   uint8_t byte = 0;

   while (*at < end) {
      byte = *(*at)++;
      if (shift < 32)
         value |= (uint32_t)(byte & 0x7f) << shift;
      shift += 7;
      if (!(byte & 0x80))
         break;
   }
   if (shift < 32 && (byte & 0x40))
      value |= ~(uint32_t)0 << shift;
   return (int32_t)value;
}

static uint32_t read_fixed(const uint8_t **at, const uint8_t *end, int size)
{
   uint32_t value = 0;

   for (int i = 0; i < size && *at < end; i++, (*at)++)
      if (i < 4)
         value |= (uint32_t)**at << (8 * i);
   return value;
}

// The names of one unit's files, as the unit's header lists them.
#define MAX_FILES 64
static const char *files[MAX_FILES];
static uint32_t file_count;

// The strings that a version 5 header points into.
static const uint8_t *strings;
static size_t strings_size;

// Reads one field of a version 5 header's table, and returns it if it is a string.
static const char *read_form(const uint8_t **at, const uint8_t *end, uint32_t form)
{
   const char *string = NULL;
   uint32_t size = 0;

   switch (form) {
   case 0x08: // DW_FORM_string
      string = (const char *)*at;
      size = (uint32_t)strnlen(string, (size_t)(end - *at)) + 1;
      break;
   case 0x1f: { // DW_FORM_line_strp
      uint32_t offset = read_fixed(at, end, 4);
      if (offset < strings_size)
         string = (const char *)strings + offset;
      break;
   }
   case 0x0b: size = 1; break; // DW_FORM_data1
   case 0x05: size = 2; break; // DW_FORM_data2
   case 0x06: case 0x0e: case 0x17: size = 4; break; // DW_FORM_data4, strp and sec_offset
   case 0x07: size = 8; break; // DW_FORM_data8
   case 0x1e: size = 16; break; // DW_FORM_data16
   case 0x0f: read_uleb(at, end); break; // DW_FORM_udata
   case 0x09: size = read_uleb(at, end); break; // DW_FORM_block
   }
   *at += size < (size_t)(end - *at) ? size : (size_t)(end - *at);
   return string;
}

// Reads one of a version 5 header's two tables, the directories or the files, and keeps the names if asked to.
static void read_table(const uint8_t **at, const uint8_t *end, int keep)
{
   uint32_t format_count = read_fixed(at, end, 1);
   const uint8_t *formats = *at;
   for (uint32_t i = 0; i < format_count; i++) {
      read_uleb(at, end);
      read_uleb(at, end);
   }

   uint32_t count = read_uleb(at, end);
   for (uint32_t i = 0; i < count && *at < end; i++) {
      const uint8_t *format = formats;
      for (uint32_t j = 0; j < format_count; j++) {
         uint32_t content = read_uleb(&format, end);
         const char *string = read_form(at, end, read_uleb(&format, end));
         // Content 1 is DW_LNCT_path.
         if (keep && content == 1 && file_count < MAX_FILES)
            files[file_count++] = string;
      }
   }
}

// A world's functions are called from the student's assembly.
// A return address in C code, such as main below, has no line in it.
static int in_assembly(uint32_t file)
{
   if (file >= file_count || !files[file])
      return 0;
   size_t length = strlen(files[file]);
   return length >= 2 && (strcmp(files[file] + length - 2, ".S") == 0 || strcmp(files[file] + length - 2, ".s") == 0);
}

// Runs one unit's line number program, as the DWARF standard describes it (versions 2 to 5), and keeps each row.
// Returns where the next unit starts.
static const uint8_t *read_unit(const uint8_t *at, const uint8_t *section_end)
{
   uint32_t length = read_fixed(&at, section_end, 4);
   if (length == 0xffffffff || length > (size_t)(section_end - at))
      return section_end;
   const uint8_t *end = at + length;

   int version = (int)read_fixed(&at, end, 2);
   if (version < 2 || version > 5)
      return end;
   if (version >= 5)
      at += 2;
   uint32_t header_length = read_fixed(&at, end, 4);
   if (header_length > (size_t)(end - at))
      return end;
   const uint8_t *program = at + header_length;

   uint32_t instruction_length = read_fixed(&at, end, 1);
   if (version >= 4)
      at += 1;
   at += 1;
   int line_base = (int8_t)read_fixed(&at, end, 1);
   uint32_t line_range = read_fixed(&at, end, 1);
   uint32_t opcode_base = read_fixed(&at, end, 1);
   const uint8_t *operand_counts = at;
   if (line_range == 0 || opcode_base == 0)
      return end;
   at += opcode_base - 1;

   // Files count from 0 in version 5, and from 1 before it.
   file_count = 0;
   if (version >= 5) {
      read_table(&at, program, 0);
      read_table(&at, program, 1);
   } else {
      while (at < program && *at)
         at += strnlen((const char *)at, (size_t)(program - at)) + 1;
      at++;
      files[file_count++] = NULL;
      while (at < program && *at) {
         if (file_count < MAX_FILES)
            files[file_count++] = (const char *)at;
         at += strnlen((const char *)at, (size_t)(program - at)) + 1;
         read_uleb(&at, program);
         read_uleb(&at, program);
         read_uleb(&at, program);
      }
   }

   uint32_t address = 0, file = 1;
   int line = 1;
   at = program;
   while (at < end) {
      uint32_t opcode = *at++;

      if (opcode >= opcode_base) {
         uint32_t adjusted = opcode - opcode_base;
         address += adjusted / line_range * instruction_length;
         line += line_base + (int)(adjusted % line_range);
         add_row(address, in_assembly(file) ? line : 0, 0);
      } else if (opcode == 0) {
         uint32_t size = read_uleb(&at, end);
         if (size == 0 || size > (size_t)(end - at))
            break;
         const uint8_t *next = at + size;
         uint32_t extended = *at++;
         if (extended == 1) {
            add_row(address, 0, 1);
            address = 0;
            file = 1;
            line = 1;
         } else if (extended == 2) {
            address = read_fixed(&at, next, (int)size - 1);
         }
         at = next;
      } else if (opcode == 1) {
         add_row(address, in_assembly(file) ? line : 0, 0);
      } else if (opcode == 2) {
         address += read_uleb(&at, end) * instruction_length;
      } else if (opcode == 3) {
         line += read_sleb(&at, end);
      } else if (opcode == 4) {
         file = read_uleb(&at, end);
      } else if (opcode == 8) {
         address += (255 - opcode_base) / line_range * instruction_length;
      } else if (opcode == 9) {
         address += read_fixed(&at, end, 2);
      } else {
         for (uint32_t i = operand_counts[opcode - 1]; i > 0; i--)
            read_uleb(&at, end);
      }
   }
   return end;
}

// Reads one section of the program's file, or returns NULL if the file has no section with that name.
static uint8_t *read_section(FILE *program, const char *wanted, size_t *size)
{
   Elf32_Ehdr header;
   Elf32_Shdr section, names;
   char name[32];

   if (fseek(program, 0, SEEK_SET) != 0 || fread(&header, sizeof header, 1, program) != 1 ||
       memcmp(header.e_ident, ELFMAG, SELFMAG) != 0 || header.e_ident[EI_CLASS] != ELFCLASS32 ||
       header.e_shentsize != sizeof section ||
       fseek(program, (long)(header.e_shoff + header.e_shstrndx * sizeof names), SEEK_SET) != 0 ||
       fread(&names, sizeof names, 1, program) != 1)
      return NULL;

   for (unsigned i = 0; i < header.e_shnum; i++) {
      memset(name, 0, sizeof name);
      if (fseek(program, (long)(header.e_shoff + i * sizeof section), SEEK_SET) != 0 ||
          fread(&section, sizeof section, 1, program) != 1 ||
          fseek(program, (long)(names.sh_offset + section.sh_name), SEEK_SET) != 0)
         return NULL;
      if (fread(name, 1, sizeof name - 1, program) == 0 || strcmp(name, wanted) != 0)
         continue;

      uint8_t *bytes = malloc(section.sh_size);
      if (bytes && fseek(program, (long)section.sh_offset, SEEK_SET) == 0 &&
          fread(bytes, 1, section.sh_size, program) == section.sh_size) {
         *size = section.sh_size;
         return bytes;
      }
      free(bytes);
      return NULL;
   }
   return NULL;
}

// The assembler writes the line of every instruction into the program's .debug_line section when it is given -g.
// That section isn't loaded with the program, so it is read from the program's file.
static void load_rows(void)
{
   FILE *program = fopen("/proc/self/exe", "re");
   size_t size = 0;

   if (!program)
      return;
   uint8_t *bytes = read_section(program, ".debug_line", &size);
   uint8_t *line_strings = read_section(program, ".debug_line_str", &strings_size);
   strings = line_strings;
   if (bytes) {
      const uint8_t *at = bytes;
      while (at < bytes + size)
         at = read_unit(at, bytes + size);
   }
   free(bytes);
   free(line_strings);
   fclose(program);
}

static int first_object(struct dl_phdr_info *info, size_t size, void *data)
{
   (void)size;
   *(uintptr_t *)data = info->dlpi_addr;
   return 1;
}

// The line is 0 if the program was built without -g.
static int caller_line(void *return_address)
{
   static uintptr_t load_address;

   if (!return_address)
      return 0;
   if (!rows_loaded) {
      rows_loaded = 1;
      load_rows();
      dl_iterate_phdr(first_object, &load_address);
   }

   // The return address is the instruction after the call, so the byte before it is inside the call.
   uint32_t address = (uint32_t)((uintptr_t)return_address - 1 - load_address);
   for (size_t i = 0; i + 1 < row_count; i++)
      if (!rows[i].end && rows[i].line && rows[i].address <= address && address < rows[i + 1].address)
         return rows[i].line;
   return 0;
}

// A student's atexit handler can't keep the program alive after _exit.
static void stop(int code)
{
   fflush(NULL);
   _exit(code);
}

const char *exec_interop(const char *name, void *return_address, const char *format, ...)
{
   va_list args;

   fprintf(calls, "%s\t%d", name, caller_line(return_address));
   va_start(args, format);
   vfprintf(calls, format, args);
   va_end(args);
   fputc('\n', calls);
   fflush(calls);

   if (getline(&reply, &reply_size, replies) < 0)
      stop(1);
   reply[strcspn(reply, "\n")] = '\0';

   char *value = strchr(reply, '\t');
   if (value)
      *value++ = '\0';
   if (strcmp(reply, "done") == 0)
      stop(0);
   if (strcmp(reply, "ok") != 0)
      stop(1);
   return value ? value : "";
}

__attribute__((constructor)) static void start_interop(void)
{
   const char *calls_path = getenv("INTEROP_CALLS");
   const char *replies_path = getenv("INTEROP_REPLIES");

   if (!calls_path || !replies_path || !(calls = fopen(calls_path, "we")) ||
       !(replies = fopen(replies_path, "re"))) {
      fputs("INTEROP_CALLS and INTEROP_REPLIES must name the two pipes.\n", stderr);
      _exit(1);
   }
   exec_interop("program_started", NULL, "");
}

// The student writes solution, as they write a function for a C test file to call in an exercise.
// Its result is ignored, so whatever it leaves in a0 can't become the program's exit code.
int main(void)
{
   solution();
   return 0;
}
