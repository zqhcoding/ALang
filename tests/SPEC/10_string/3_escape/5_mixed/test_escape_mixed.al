#!al

# SPEC 10.3.5: Mixed escape sequences

s = "line1\nline2\t\"quoted\"\nline3\\path"
assert(s.len == 31)

# Check parts exist
assert(s.contains("line1"))
assert(s.contains("line2"))
assert(s.contains("quoted"))
assert(s.contains("line3"))
assert(s.contains("path"))

# Newline positions: "line1"=5 chars, \n at index 5
assert(s.find("\n") == 5)

# Tab position: "line1"+\n="line1\n"=6 chars, "line2"=5 chars, \t at index 11
assert(s.find("\t") == 11)

<: "PASS: §10.3.5 escape mixed\n"
