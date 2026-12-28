#!/usr/bin/env bash

# Synopsis:
# Build the program in a folder once, so bin/run-program.sh can run it any number of times.

# Arguments:
# $1: path to the folder that holds the program's .S and .c files, with main.S as the student's file

# Output:
# The assembler's and compiler's output, error output and exit code.
# The built program is left in the folder as `program`,
# and the features it adds to the runner's are listed in `program.features`.

# Example:
# ./bin/build-program.sh path/to/program/folder/

if [[ -z "${1:-}" ]]; then
    echo "usage: ./bin/build-program.sh path/to/program/folder/" >&2
    exit 1
fi

if [ -n "${INTEROP_CALLS:-}" ]; then
    printf '@launched\ttests.results_per_test\ttests.task_ids\tprograms.stdout\n' > "${INTEROP_CALLS}"
fi

runner_dir=$(cd "$(dirname "$0")/.." && pwd)
support_dir="${runner_dir}/program-support"

cd "$1" || exit 1

: > program.features

work_dir=$(mktemp -d) || exit 1
trap 'rm -rf "${work_dir}"' EXIT

# zig writes to its global cache even when everything it needs is already there.
# The image's cache can't be written to in a read-only container, so a copy takes over, as in bin/run.sh.
if [[ -n "${ZIG_GLOBAL_CACHE_DIR:-}" && ! -w "${ZIG_GLOBAL_CACHE_DIR}" ]]; then
    cp -a "${ZIG_GLOBAL_CACHE_DIR}" "${work_dir}/zig-global" || exit 1
    export ZIG_GLOBAL_CACHE_DIR="${work_dir}/zig-global"
fi
export ZIG_LOCAL_CACHE_DIR="${work_dir}/zig-local"

# The student's own code is built first, so the assembler's errors and warnings describe it.
# -g keeps each instruction's line number in the program.
# A static program needs no RISC-V libraries when it runs.
zig cc -target riscv32-linux-musl -g -Wall -Wextra -static -o program ./*.S ./*.c || exit

if [[ ! -f main.S ]]; then
    exit 0
fi

# Then the program is built again from a copy of main.S that sends each line as it starts,
# and the registers and data each line changed. Every line stays where it was.
mkdir -p .worlds
other_files=$(ls ./*.S ./*.c | grep -vx './main.S')
# shellcheck disable=SC2046
awk -f "${runner_dir}/bin/world_results.awk" $(ls ./*.c 2> /dev/null) > .worlds/results
awk -v results=.worlds/results -f "${runner_dir}/bin/trace_lines.awk" main.S main.S > .worlds/main.S || exit 0

# If the copy doesn't build, the program built from the student's code is kept, and no lines are sent.
# shellcheck disable=SC2086
if zig cc -target riscv32-linux-musl -g -w -static -I. -include "${support_dir}/worlds_trace.h" \
    -o .worlds/program .worlds/main.S ${other_files} \
    "${support_dir}/worlds_trace.o" "${support_dir}/worlds_trace_entry.o" > /dev/null 2>&1; then
    mv .worlds/program program
    printf 'programs.executed_lines\n' >> program.features
fi
