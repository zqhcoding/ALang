#!al

# SPEC 10.3.1: Newline escape sequence

s = "hello\nworld"
assert(s.len == 11)

# Verify newline is not a regular character
assert(s != "hello world")

# First line is "hello"
assert(s.find("\n") == 5)

# Split on newline
parts = s.split("\n")
assert(parts.len == 2)
assert(parts[0] == "hello")
assert(parts[1] == "world")

<: "PASS: §10.3.1 escape newline\n"
