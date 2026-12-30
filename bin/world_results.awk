# Synopsis:
# List what each C function in a program's .c files returns, for bin/trace_lines.awk.

# Usage:
# awk -f bin/world_results.awk *.c > results

# Output:
# One line for each function defined or declared at the start of a line: its name, then
# `void` if it returns nothing, or `a0` if it returns anything else.

/^[A-Za-z_]/ && /\(/ && !/^(typedef|return|if|for|while|switch|struct [A-Za-z_]+ *\{)/ {
    head = $0
    gsub(/__attribute__ *\(\([^)]*\)\)/, "", head)
    sub(/\(.*/, "", head)
    gsub(/\*/, " * ", head)
    count = split(head, words, " ")
    if (count < 2) next
    name = words[count]
    if (name !~ /^[A-Za-z_][A-Za-z0-9_]*$/) next
    type = ""
    for (i = 1; i < count; i++) type = type " " words[i]
    if (type !~ /\*/ && type ~ /(^| )void( |$)/) print name " void"
    else print name " a0"
}
