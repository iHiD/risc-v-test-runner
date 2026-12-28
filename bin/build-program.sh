#!/usr/bin/env bash

# Synopsis:
# Build the program in a folder once, so bin/run-program.sh can run it any number of times.

# Arguments:
# $1: path to the folder that holds the program's .S and .c files

# Output:
# The assembler's and compiler's output, error output and exit code.
# The built program is left in the folder as `program`.

# Example:
# ./bin/build-program.sh path/to/program/folder/

if [[ -z "${1:-}" ]]; then
    echo "usage: ./bin/build-program.sh path/to/program/folder/" >&2
    exit 1
fi

if [ -n "${INTEROP_CALLS:-}" ]; then
    printf '@launched\ttests.results_per_test\ttests.task_ids\tprograms.stdout\tprograms.stdout_per_line\n' > "${INTEROP_CALLS}"
fi

runner_dir=$(cd "$(dirname "$0")/.." && pwd)
support_dir="${runner_dir}/program-support"

cd "$1" || exit 1

work_dir=$(mktemp -d) || exit 1
trap 'rm -rf "${work_dir}"' EXIT

# zig writes to its global cache even when everything it needs is already there.
# The image's cache can't be written to in a read-only container, so a copy takes over, as in bin/run.sh.
if [[ -n "${ZIG_GLOBAL_CACHE_DIR:-}" && ! -w "${ZIG_GLOBAL_CACHE_DIR}" ]]; then
    cp -a "${ZIG_GLOBAL_CACHE_DIR}" "${work_dir}/zig-global" || exit 1
    export ZIG_GLOBAL_CACHE_DIR="${work_dir}/zig-global"
fi
export ZIG_LOCAL_CACHE_DIR="${work_dir}/zig-local"

# -g keeps each instruction's line number in the program.
# A static program needs no RISC-V libraries when it runs.
# The student's calls to printf, puts, putchar and write go to program-support/worlds_stdout.c,
# which sends what they print to the caller with the line of the call.
zig cc -target riscv32-linux-musl -g -Wall -Wextra -static -include "${support_dir}/worlds_stdout.h" \
    -o program ./*.S ./*.c "${support_dir}/worlds_stdout.o" "${support_dir}/worlds_lines.o"
