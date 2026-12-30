// Linked into programs that bin/build-program.sh builds, for program-support/worlds_errors.c and worlds_stdout.c.
// __worlds_line_at gives the line of main.S that an instruction came from, or 0 if it came from anywhere else.
//
// The assembler writes the line of every instruction into the program's .debug_line section when it is given -g.
// That section isn't loaded with the program, so it is read from the program's own file on the first lookup,
// as interop.c does for world calls. The image has no addr2line.

#define _GNU_SOURCE

#include <elf.h>
#include <link.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FILES 256

// One row of the line table: the instructions from this address up to the next row's came from this line.
// The line is 0 for instructions that didn't come from main.S, and for the end of a run of rows.
struct row {
   uint32_t address;
   int line;
};

static struct row *rows;
static size_t row_count, row_capacity;
static int loaded;
static uintptr_t load_address;

static const uint8_t *strings;
static size_t strings_size;
static const char *files[MAX_FILES];
static uint32_t file_count;

static void add_row(uint32_t address, int line)
{
   if (row_count == row_capacity) {
      size_t capacity = row_capacity ? row_capacity * 2 : 256;
      struct row *more = realloc(rows, capacity * sizeof *rows);
      if (!more)
         return;
      rows = more;
      row_capacity = capacity;
   }
   rows[row_count].address = address;
   rows[row_count].line = line;
   row_count++;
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
   int32_t value = 0;
   int shift = 0;
   uint8_t byte = 0;
   while (*at < end) {
      byte = *(*at)++;
      if (shift < 32)
         value |= (int32_t)((uint32_t)(byte & 0x7f) << shift);
      shift += 7;
      if (!(byte & 0x80))
         break;
   }
   if (shift < 32 && (byte & 0x40))
      value |= (int32_t)(~0u << shift);
   return value;
}

static uint32_t read_fixed(const uint8_t **at, const uint8_t *end, int size)
{
   uint32_t value = 0;
   for (int i = 0; i < size && *at < end; i++)
      value |= (uint32_t)*(*at)++ << (8 * i);
   if (size > 4)
      *at += size - 4 < end - *at ? size - 4 : end - *at;
   return value;
}

// Reads one attribute of a version 5 file entry, and returns it if it is a string.
static const char *read_form(const uint8_t **at, const uint8_t *end, uint32_t form)
{
   const char *text = NULL;
   switch (form) {
   case 0x08: // DW_FORM_string
      text = (const char *)*at;
      *at += strnlen(text, (size_t)(end - *at)) + 1;
      return text;
   case 0x1f: { // DW_FORM_line_strp
      uint32_t offset = read_fixed(at, end, 4);
      return strings && offset < strings_size ? (const char *)strings + offset : NULL;
   }
   case 0x0b: *at += 1; return NULL; // DW_FORM_data1
   case 0x05: *at += 2; return NULL; // DW_FORM_data2
   case 0x06: *at += 4; return NULL; // DW_FORM_data4
   case 0x07: *at += 8; return NULL; // DW_FORM_data8
   case 0x1e: *at += 16; return NULL; // DW_FORM_data16
   case 0x0f: read_uleb(at, end); return NULL; // DW_FORM_udata
   case 0x09: *at += read_uleb(at, end); return NULL; // DW_FORM_block
   default: *at = end; return NULL;
   }
}

// Reads a version 5 table of directories or files. Only the names of files are kept.
static void read_table(const uint8_t **at, const uint8_t *end, int keep)
{
   uint32_t format_count = read_fixed(at, end, 1);
   uint32_t formats[16][2];
   for (uint32_t i = 0; i < format_count; i++) {
      uint32_t kind = read_uleb(at, end), form = read_uleb(at, end);
      if (i < 16) {
         formats[i][0] = kind;
         formats[i][1] = form;
      }
   }
   uint32_t count = read_uleb(at, end);
   for (uint32_t i = 0; i < count && *at < end; i++) {
      const char *name = NULL;
      for (uint32_t j = 0; j < format_count && j < 16; j++) {
         const char *text = read_form(at, end, formats[j][1]);
         if (formats[j][0] == 1) // DW_LNCT_path
            name = text;
      }
      if (keep && file_count < MAX_FILES)
         files[file_count++] = name;
   }
}

static int is_main(uint32_t file)
{
   if (file >= file_count || !files[file])
      return 0;
   const char *slash = strrchr(files[file], '/');
   return strcmp(slash ? slash + 1 : files[file], "main.S") == 0;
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
         add_row(address, is_main(file) ? line : 0);
      } else if (opcode == 0) {
         uint32_t size = read_uleb(&at, end);
         if (size == 0 || size > (size_t)(end - at))
            break;
         const uint8_t *next = at + size;
         uint32_t extended = *at++;
         if (extended == 1) {
            add_row(address, 0);
            address = 0;
            file = 1;
            line = 1;
         } else if (extended == 2) {
            address = read_fixed(&at, next, (int)size - 1);
         }
         at = next;
      } else if (opcode == 1) {
         add_row(address, is_main(file) ? line : 0);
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

static int first_object(struct dl_phdr_info *info, size_t size, void *data)
{
   (void)size;
   *(uintptr_t *)data = info->dlpi_addr;
   return 1;
}

static void load(void)
{
   FILE *program = fopen("/proc/self/exe", "re");
   size_t size = 0;

   loaded = 1;
   dl_iterate_phdr(first_object, &load_address);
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
   strings = NULL;
   fclose(program);
}

int __worlds_line_at(uintptr_t address)
{
   if (!loaded)
      load();
   uint32_t offset = (uint32_t)(address - load_address);
   for (size_t i = 0; i + 1 < row_count; i++)
      if (rows[i].line && rows[i].address <= offset && offset < rows[i + 1].address)
         return rows[i].line;
   return 0;
}
