#!/usr/bin/env bash

# Synopsis:
# Build the program in a folder once, so bin/run-program.sh can run it any number of times.

# Arguments:
# $1: path to the folder that holds the program's .S and .c files, with main.S as the student's file

# Output:
# The assembler's and compiler's output, error output and exit code.
# The built program is left in the folder as `program`,
# and the features it adds to the runner's are listed in `program.features`.
# If the program doesn't build, the script also sends an error_raised event to the caller for each error.

# Example:
# ./bin/build-program.sh path/to/program/folder/

if [[ -z "${1:-}" ]]; then
    echo "usage: ./bin/build-program.sh path/to/program/folder/" >&2
    exit 1
fi

if [ -n "${INTEROP_CALLS:-}" ]; then
    printf '@launched\ttests.results_per_test\ttests.task_ids\tprograms.stdout\tprograms.structured_errors\tprograms.stdout_per_line\n' > "${INTEROP_CALLS}"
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

# The program is built from a copy of main.S that sends each line as it starts,
# and the registers and data each line changed. Every line stays where it was.
# -g keeps each instruction's line number in the program.
# A static program needs no RISC-V libraries when it runs.
# program-support/worlds_errors.c reports a crash, so bin/run-program.sh can send it as an error.
# The student's calls to printf, puts, putchar and write go to program-support/worlds_stdout.c,
# which sends what they print to the caller with the line of the call.
support_objects=("${support_dir}/worlds_errors.o" "${support_dir}/worlds_stdout.o" "${support_dir}/worlds_lines.o")
traced=false
if [[ -f main.S ]]; then
    mkdir -p .worlds
    other_files=$(ls ./*.S ./*.c | grep -vx './main.S')
    # shellcheck disable=SC2046
    awk -f "${runner_dir}/bin/world_results.awk" $(ls ./*.c 2> /dev/null) > .worlds/results
    # shellcheck disable=SC2086
    if awk -v results=.worlds/results -f "${runner_dir}/bin/trace_lines.awk" main.S main.S > .worlds/main.S \
        && zig cc -target riscv32-linux-musl -g -Wall -Wextra -static -I. \
            -include "${support_dir}/worlds_trace.h" -include "${support_dir}/worlds_stdout.h" \
            -o .worlds/program .worlds/main.S ${other_files} "${support_objects[@]}" \
            "${support_dir}/worlds_trace.o" "${support_dir}/worlds_trace_entry.o" > "${work_dir}/traced-output" 2>&1; then
        traced=true
    fi
fi

# If the copy built without a word from the assembler, compiler or linker, the student's code builds the same way, and it's the program.
if [[ "${traced}" == true && ! -s "${work_dir}/traced-output" ]]; then
    mv .worlds/program program
    printf 'programs.executed_lines\n' >> program.features
    "${runner_dir}/bin/program-errors.sh" functions .
    exit 0
fi

# Otherwise the student's own code is built, so its errors and warnings name the lines of main.S.
zig cc -target riscv32-linux-musl -g -Wall -Wextra -static -include "${support_dir}/worlds_stdout.h" \
    -o program ./*.S ./*.c "${support_objects[@]}" 2> "${work_dir}/build-output"
exit_code=$?
cat "${work_dir}/build-output" >&2

if [[ "${exit_code}" -ne 0 ]]; then
    "${runner_dir}/bin/program-errors.sh" compile "${work_dir}/build-output" .
    exit "${exit_code}"
fi
"${runner_dir}/bin/program-errors.sh" functions .

# If the copy built with warnings, it's still the program.
# If it didn't build, the program built from the student's code is kept, and no lines are sent.
if [[ "${traced}" == true ]]; then
    mv .worlds/program program
    printf 'programs.executed_lines\n' >> program.features
fi
