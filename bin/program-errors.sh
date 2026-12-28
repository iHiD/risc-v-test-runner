#!/usr/bin/env bash

# Synopsis:
# Send a program's errors to the caller as error_raised and error_frame_added events.

# Usage:
# program-errors.sh compile <build-output-file> <program-dir>
#   Sends one event for each error from the assembler, the compiler or the linker.
# program-errors.sh functions <program-dir>
#   Writes program.functions, which names the function that each line of main.S is in.
# program-errors.sh crash <program-dir> <crash-report-file>
#   Sends the signal that stopped the program, and the places in main.S that were running.
#   program-support/worlds_errors.c writes the report.

# Environment:
# INTEROP_CALLS is the path of the pipe the events are written to.

# Each field of an event has its tabs, new lines, carriage returns and backslashes escaped.
escape='
function escape(field) {
    gsub(/\\/, "\\\\", field)
    gsub(/\t/, "\\t", field)
    gsub(/\r/, "\\r", field)
    gsub(/\n/, "\\n", field)
    return field
}
'

send() {
    if [[ -n "${INTEROP_CALLS:-}" ]]; then
        cat >> "${INTEROP_CALLS}"
    else
        cat > /dev/null
    fi
}

# clang writes `main.S:5:22: error: <message>`, then the line it read and a line with a caret under the column.
# The C preprocessor runs before the assembler and squeezes the spaces between words,
# so the column is moved back to the same character in the student's own line of main.S.
# The linker writes `ld.lld: error: <message>`, then `>>> referenced by main.S:4` when it knows the line.
compile_errors() {
    student_file="$2/main.S"
    if [[ ! -f "${student_file}" ]]; then student_file=/dev/null; fi
    awk "${escape}"'
    function finish() {
        if (message == "") return
        printf "@error_raised\tcompile\t%s\t\t%s", line, escape(message)
        if (file != "") printf "\tfile\t%s", escape(file)
        if (column != "") printf "\tstart_column\t%s", column
        printf "\traw\t%s\n", escape(raw)
        sent = 1
        message = ""
        file = ""; line = ""; column = ""
    }
    function base(name) {
        sub(/.*\//, "", name)
        return name
    }
    # The place of the character at column in shown, counted in the original text without its spaces and comments.
    function original_column(shown, original, column,    count, i, c, in_comment) {
        count = 0
        for (i = 1; i < column && i <= length(shown); i++)
            if (substr(shown, i, 1) !~ /[ \t]/) count++
        in_comment = 0
        for (i = 1; i <= length(original); i++) {
            if (in_comment) {
                if (substr(original, i, 2) == "*/") { in_comment = 0; i++ }
                continue
            }
            if (substr(original, i, 2) == "/*") { in_comment = 1; i++; continue }
            if (substr(original, i, 2) == "//") break
            c = substr(original, i, 1)
            if (c ~ /[ \t]/) continue
            if (count == 0) return i
            count--
        }
        return column
    }
    FILENAME == ARGV[1] { source[FNR] = $0; next }
    { all = all (all != "" ? "\n" : "") $0 }
    awaiting_source { awaiting_source = 0; if (file == "main.S" && line in source) column = original_column($0, source[line], column); next }
    match($0, /^[^: ]+:[0-9]+:[0-9]+: (fatal )?error: /) {
        finish()
        split($0, parts, ":")
        file = base(parts[1]); line = parts[2]; column = parts[3]
        message = substr($0, RLENGTH + 1); raw = $0; sub(/^[^ :]*\//, "", raw)
        awaiting_source = 1
        next
    }
    match($0, /^[^ ]*ld(\.lld)?: error: /) {
        finish()
        message = substr($0, RLENGTH + 1); raw = $0; sub(/^[^ :]*\//, "", raw)
        linker = 1
        next
    }
    linker && match($0, /^>>> (referenced by|defined at) [^ :]+:[0-9]+/) {
        if (line == "") {
            place = substr($0, RSTART, RLENGTH); sub(/^>>> (referenced by|defined at) /, "", place)
            split(place, parts, ":")
            file = base(parts[1]); line = parts[2]
            raw = raw "\n" $0
        }
        next
    }
    /^>>> / { next }
    { linker = 0 }
    END {
        finish()
        if (!sent && all != "") printf "@error_raised\tcompile\t\t\t%s\traw\t%s\n", escape(all), escape(all)
    }' "${student_file}" "$1" | send
}

# A label starts a function if the file makes it global, gives it the type @function, or calls it.
# Each line of program.functions is the line a function starts on, and its name.
functions() {
    if [[ ! -f "$1/main.S" ]]; then
        : > "$1/program.functions"
        return
    fi
    awk '
    function code(text) { sub(/\/\/.*/, "", text); sub(/#.*/, "", text); return text }
    FNR == NR {
        text = code($0)
        if (match(text, /^[ \t]*\.(globl|global)[ \t]+[A-Za-z_.$][A-Za-z0-9_.$]*/)) {
            name = substr(text, RSTART, RLENGTH); sub(/^[ \t]*\.[a-z]+[ \t]+/, "", name)
            is_function[name] = 1
        }
        if (text ~ /^[ \t]*\.type[ \t]/ && text ~ /function/) {
            name = text; sub(/^[ \t]*\.type[ \t]+/, "", name); sub(/[ \t,].*/, "", name)
            is_function[name] = 1
        }
        while (match(text, /(^|[ \t:;])(call|tail|jal)[ \t]+([A-Za-z0-9_]+[ \t]*,[ \t]*)?[A-Za-z_.$][A-Za-z0-9_.$]*/)) {
            name = substr(text, RSTART, RLENGTH); sub(/.*[ \t,]/, "", name)
            is_function[name] = 1
            text = substr(text, RSTART + RLENGTH)
        }
        next
    }
    {
        text = code($0)
        while (match(text, /^[ \t]*[A-Za-z_.$][A-Za-z0-9_.$]*:/)) {
            name = substr(text, RSTART, RLENGTH); sub(/^[ \t]*/, "", name); sub(/:$/, "", name)
            if (name in is_function) print FNR "\t" name
            text = substr(text, RLENGTH + 1)
        }
    }' "$1/main.S" "$1/main.S" > "$1/program.functions"
}

# The crashing instruction comes first. The return address in ra is the caller only if it is in another function.
crash_errors() {
    program_dir=$1
    report=$2
    touch "${program_dir}/program.functions"
    awk "${escape}"'
    FILENAME == ARGV[1] { function_at[$1] = $2; next }
    $1 == "signal" { signal = $2; next }
    $1 == "message" { message = $0; sub(/^message /, "", message); next }
    $1 == "line" { traced_line = $2; next }
    { places++; kinds[places] = $1; place_line[places] = $2 + 0 }
    function function_of(line,    l) {
        for (l = line; l > 0; l--) if (l in function_at) return function_at[l]
        return ""
    }
    END {
        for (i = 1; i <= places; i++) {
            if (kinds[i] == "stack") continue
            name = function_of(place_line[i])
            if (kinds[i] == "ra" && frames > 0 && name == frame_function[frames]) continue
            if (frames > 0 && place_line[i] == frame_line[frames]) continue
            frames++
            frame_line[frames] = place_line[i]
            frame_function[frames] = name
        }
        # A word on the stack is used only when nothing else is in main.S, and only the first one.
        for (i = 1; i <= places && frames == 0; i++) {
            if (kinds[i] != "stack") continue
            frames = 1
            frame_line[1] = place_line[i]
            frame_function[1] = function_of(place_line[i])
        }
        line = traced_line != "" ? traced_line : (frames > 0 ? frame_line[1] : "")
        printf "@error_raised\truntime\t%s\t%s\t%s", line, signal, escape(message)
        if (line != "") printf "\tfile\tmain.S"
        printf "\n"
        for (i = 1; i <= frames; i++) printf "@error_frame_added\t%s\tmain.S\t%s\n", frame_line[i], escape(frame_function[i])
    }' "${program_dir}/program.functions" "${report}" | send
}

case "$1" in
    compile) compile_errors "$2" "$3" ;;
    functions) functions "$2" ;;
    crash) crash_errors "$2" "$3" ;;
    *)
        echo "usage: bin/program-errors.sh compile <build-output-file> <program-dir> | functions <program-dir> | crash <program-dir> <crash-report-file>" >&2
        exit 1
        ;;
esac
