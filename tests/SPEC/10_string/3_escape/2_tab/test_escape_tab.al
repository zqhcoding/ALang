#!al

# SPEC 10.3.2: Tab escape sequence

s = "col1\tcol2\tcol3"
assert(s.len == 14)

# Tab is one byte
assert(s[4] == "\t")

# Split on tab
parts = s.split("\t")
assert(parts.len == 3)
assert(parts[0] == "col1")
assert(parts[1] == "col2")
assert(parts[2] == "col3")

<: "PASS: §10.3.2 escape tab\n"
