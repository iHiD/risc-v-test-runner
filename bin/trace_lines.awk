# Synopsis:
# Write a copy of the student's main.S that sends each line as it starts, for bin/build-program.sh.

# Usage:
# awk -v results=<file> -f bin/trace_lines.awk main.S main.S > traced.S
# The file is read twice: first for the labels it defines, then to write the copy.
# Each line of the results file is a world function's name and what it returns: void or a0.
# The copy is built with -include program-support/worlds_trace.h, which defines the macro.

# Output:
# Each instruction line in an executable section gets `__worlds_line <line>;` in front of its instruction,
# after its labels, so no line moves and a branch to a label still runs the trace.
# At the end, two tables for program-support/worlds_trace.c:
# __worlds_lines, with whether each line calls out of main.S,
# and __worlds_data, with each label in a data section that has numbers after it.
# Directives, labels on their own, comments, preprocessor lines and the bodies of .macro blocks are left as they are.

BEGIN {
    NO_CALL = 0; CALL_WITHOUT_RESULT = 1; CALL_WITH_RESULT = 2
    while (results != "" && (getline entry < results) > 0) {
        split(entry, parts, " ")
        returns[parts[1]] = parts[2]
    }
    split("byte 1 half 2 hword 2 short 2 2byte 2 word 4 int 4 long 4 4byte 4 quad 8 dword 8 8byte 8 float 4 single 4 double 8", widths, " ")
    for (i = 1; i in widths; i += 2) width_of[widths[i]] = widths[i + 1]
    section = "text"
}

# The text of a line with its comments taken out, keeping the place of everything else.
# A /* */ comment can run over several lines, so in_comment carries over.
# A # starts a comment that runs to the end of the line.
function code_of(text,    result, end, start, comment, hash) {
    result = ""
    while (text != "") {
        if (in_comment) {
            end = index(text, "*/")
            if (!end) return result
            result = result sprintf("%" (end + 1) "s", "")
            text = substr(text, end + 2)
            in_comment = 0
            continue
        }
        start = index(text, "/*")
        comment = index(text, "//")
        hash = index(text, "#")
        if (hash && (!comment || hash < comment)) comment = hash
        if (comment && (!start || comment < start)) return result substr(text, 1, comment - 1)
        if (!start) return result text
        result = result substr(text, 1, start - 1) "  "
        text = substr(text, start + 2)
        in_comment = 1
    }
    return result
}

function trim(text) {
    sub(/^[ \t]+/, "", text)
    sub(/[ \t]+$/, "", text)
    return text
}

# The length of the labels at the start of a line, such as `loop:` or `1:`.
function labels_length(text,    length_so_far) {
    length_so_far = 0
    while (match(substr(text, length_so_far + 1), /^[ \t]*([A-Za-z_.$][A-Za-z0-9_.$]*|[0-9]+):/))
        length_so_far += RLENGTH
    return length_so_far
}

function label_names(text, names,    count, rest, name) {
    count = 0
    rest = text
    while (match(rest, /^[ \t]*([A-Za-z_.$][A-Za-z0-9_.$]*|[0-9]+):/)) {
        name = trim(substr(rest, 1, RLENGTH - 1))
        names[++count] = name
        rest = substr(rest, RLENGTH + 1)
    }
    return count
}

function set_section(name, flags) {
    previous_section = section
    if (name ~ /^\.text/ || name ~ /^\.init/ || name ~ /^\.fini/ || flags ~ /x/) section = "text"
    else section = "data"
}

# Follows .text, .data, .section and the like, and .macro blocks, for one statement.
function follow_directive(statement,    word, rest, parts, swap) {
    word = statement; sub(/[ \t,].*/, "", word)
    rest = trim(substr(statement, length(word) + 1))
    if (word == ".macro") macro_depth++
    else if (word == ".endm") { if (macro_depth > 0) macro_depth-- }
    else if (macro_depth > 0) return
    else if (word == ".text") set_section(".text", "")
    else if (word == ".data" || word == ".bss" || word == ".rodata") set_section(word, "")
    else if (word == ".section" || word == ".pushsection") {
        if (word == ".pushsection") stack[++stack_depth] = section
        split(rest, parts, ",")
        set_section(trim(parts[1]), parts[2])
    }
    else if (word == ".popsection") { if (stack_depth > 0) { previous_section = section; section = stack[stack_depth--] } }
    else if (word == ".previous") { swap = section; section = previous_section; previous_section = swap }
}

# The number of values in a directive's operands, such as 3 for `.word 1, 2, 3`.
function value_count(operands,    parts) {
    if (trim(operands) == "") return 1
    return split(operands, parts, ",")
}

# Remembers a data label that has numbers after it.
function note_data(statement,    word, operands, size, parts) {
    if (pending_count == 0) return
    word = statement; sub(/[ \t].*/, "", word)
    operands = trim(substr(statement, length(word) + 1))
    sub(/^\./, "", word)
    if (word ~ /^(align|balign|p2align|globl|global|type|size|local|hidden)$/) return
    if (word in width_of) {
        add_data(width_of[word], value_count(operands), word ~ /^(float|single|double)$/)
    } else if (word ~ /^(skip|space|zero)$/) {
        split(operands, parts, ",")
        size = trim(parts[1])
        if (size == "1" || size == "2" || size == "4" || size == "8") add_data(size, 1, 0)
    }
    pending_count = 0
}

function add_data(width, count, is_float,    i) {
    if (count > 16) count = 16
    for (i = 1; i <= pending_count; i++) {
        data_count++
        data_name[data_count] = pending[i]
        data_width[data_count] = width
        data_values[data_count] = count
        data_float[data_count] = is_float
    }
}

# What a call out of main.S returns, from the world's C files.
function call_kind(target) {
    if (target in returns && returns[target] == "void") return CALL_WITHOUT_RESULT
    return CALL_WITH_RESULT
}

# Whether a branch or jump goes to a label outside main.S.
function leaves_file(target) {
    return target != "" && !(target in defined) && target !~ /^[0-9]+[bf]$/
}

# Whether an instruction leaves main.S, and what comes back.
function instruction_call(statement,    word, operands, parts, count, i, target) {
    word = statement; sub(/[ \t].*/, "", word)
    word = tolower(word)
    operands = trim(substr(statement, length(word) + 1))
    count = split(operands, parts, ",")
    for (i = 1; i <= count; i++) parts[i] = trim(parts[i])
    target = count > 0 ? parts[count] : ""
    if (word == "ecall") return CALL_WITH_RESULT
    if (word == "jr") return parts[1] == "ra" || parts[1] == "x1" ? NO_CALL : CALL_WITH_RESULT
    if (word == "jalr") {
        if (count >= 2 && (parts[1] == "zero" || parts[1] == "x0") && operands ~ /(^|[^A-Za-z0-9_])(ra|x1)([^A-Za-z0-9_]|$)/) return NO_CALL
        return CALL_WITH_RESULT
    }
    if (word == "jump") target = parts[1]
    if (word ~ /^(call|tail|jal|j|jump)$/ || word ~ /^b(eq|ne|lt|ge|ltu|geu|gt|le|gtu|leu)z?$/) {
        if (leaves_file(target)) return call_kind(target)
    }
    return NO_CALL
}

FNR == NR {
    count = label_names(code_of($0), names)
    for (i = 1; i <= count; i++) defined[names[i]] = 1
    next
}

FNR == 1 { in_comment = 0 }

{
    original = $0
    started_in_comment = in_comment

    # Preprocessor lines, and the lines that a backslash at the end joins to them, are left as they are.
    if (in_directive || (!in_comment && original ~ /^[ \t]*#/)) {
        in_directive = original ~ /\\$/
        print original
        next
    }

    code = code_of(original)
    split("", names)
    label_count = label_names(code, names)
    start = labels_length(code)
    rest = substr(code, start + 1)

    # Statements on one line are separated by ;.
    statement_count = split(rest, statements, ";")
    instruction_found = 0
    call = NO_CALL
    match(rest, /^[ \t]*/)
    indent = RLENGTH
    if (label_count > 0 && macro_depth == 0 && section == "data") {
        for (i = 1; i <= label_count; i++) if (names[i] !~ /^[0-9]+$/) pending[++pending_count] = names[i]
    }
    for (i = 1; i <= statement_count; i++) {
        statement = trim(statements[i])
        if (statement == "") continue
        if (statement ~ /^\./ && statement !~ /^\.insn([ \t]|$)/) {
            if (macro_depth == 0 && section == "data") note_data(statement)
            follow_directive(statement)
            continue
        }
        if (macro_depth > 0 || section != "text") continue
        instruction_found = 1
        if (call == NO_CALL) call = instruction_call(statement)
    }

    if (instruction_found) {
        lines++
        line_number[lines] = FNR
        line_call[lines] = call
        # A line that starts inside a /* */ comment gets the trace after the comment ends,
        # as a statement of its own.
        place = start + indent
        separator = ""
        if (started_in_comment) { place = index(original, "*/") + 1; separator = " ;" }
        original = substr(original, 1, place) separator "__worlds_line " FNR "; " substr(original, place + 1)
    }
    print original
}

END {
    print ""
    print ".section .data"
    print ".balign 4"
    print ".globl __worlds_lines"
    print "__worlds_lines:"
    for (i = 1; i <= lines; i++) printf "        .word %d, %d\n", line_number[i], line_call[i]
    print "        .word 0, 0"
    print ".globl __worlds_data"
    print "__worlds_data:"
    for (i = 1; i <= data_count; i++) {
        printf "        .word %s, .L__worlds_name_%d\n", data_name[i], i
        printf "        .word %d, %d, %d, 0\n", data_width[i], data_values[i], data_float[i]
    }
    print "        .word 0, 0"
    print "        .word 0, 0, 0, 0"
    print ".section .rodata"
    for (i = 1; i <= data_count; i++) printf ".L__worlds_name_%d: .asciz \"%s\"\n", i, data_name[i]
}
