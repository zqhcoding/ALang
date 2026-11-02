#!al

# SPEC 10.5: Multi-line strings (via escape sequences)

s = "line1\nline2\nline3"
assert(s.len == 17)

# Split into lines
lines = s.split("\n")
assert(lines.len == 3)
assert(lines[0] == "line1")
assert(lines[1] == "line2")
assert(lines[2] == "line3")

# Multi-line string with more content
multiline = "hello\nworld"
assert(multiline.len == 11)
assert(multiline.find("\n") == 5)

<: "PASS: §10.5 multiline string\n"
