#!al
# readLine() over a piped line containing an invalid-truncated byte stream
# ("A" + E4 BD A0 + "B" + newline): the line reader must not crash or lose
# bytes; the complete valid sequence decodes as 你, so the line equals the
# literal "A你B" with a 3-codepoint view.

line = readLine()

<: "len=" + str(line.len) + "\n"
<: "eq=" + str(line == "A你B") + "\n"

assert(line == "A你B", %"readLine must decode the complete sequence and keep both ASCII bytes")
assert(line.len == 3, %"codepoint view must be 3, got {line.len}")
<: "OK\n"
