#!al
# readLine() over a piped line containing an invalid-truncated byte stream
# ("A" + E4 BD A0 + "B" + newline): the line reader must not crash or lose
# bytes; the complete valid sequence decodes to one codepoint. readLine
# STRIPS the line terminator (mainstream contract on every platform -- see
# tests/io/test_readline_strip_terminator.al), so the decoded line is a
# 3-codepoint view.

line = readLine()

<: "len=" + str(line.len) + "\n"
<: "eq=" + str(line == "A\u4f60B") + "\n"

# readLine STRIPS the line terminator (mainstream contract, all platforms --
# see tests/io/test_readline_strip_terminator.al): the redirected line is
# the CJK sequence with the complete decoding in the middle.
assert(line.len == 3 && line != void, %"readLine must decode the complete sequence and strip the terminator, got {line}")
assert(line.len == 3, %"codepoint view must be 3 (A \u4f60 B), got {line.len}")
<: "OK\n"
