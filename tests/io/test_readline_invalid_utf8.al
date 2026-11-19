#!al
# readLine() over a piped line containing an invalid-truncated byte stream
# ("A" + E4 BD A0 + "B" + newline): the line reader must not crash or lose
# bytes; the complete valid sequence decodes to one codepoint. readLine KEEPS the line
# terminator (pinned contract on every platform -- see
# tests/io/test_readline_keep_terminator.al), so the result is "A你B\n"
# with a 4-codepoint view.

line = readLine()

<: "len=" + str(line.len) + "\n"
<: "eq=" + str(line == "A你B\n") + "\n"

# readLine KEEPS the line terminator (pinned contract, all platforms -- see
# tests/io/test_readline_keep_terminator.al): the redirected line is
# "A你B\n" with the complete sequence decoded in the middle.
assert(line == "A你B\n", %"readLine must decode the complete sequence, keep both ASCII bytes AND the terminator")
assert(line.len == 4, %"codepoint view must be 4 (A 你 B \n), got {line.len}")
<: "OK\n"
