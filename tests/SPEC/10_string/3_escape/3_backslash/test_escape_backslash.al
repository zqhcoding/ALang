#!al

# SPEC 10.3.3: Backslash escape sequence

s = "path\\to\\file"
assert(s == "path\\to\\file")

# Verify it contains single backslashes
assert(s.len == 12)

# Split on backslash
parts = s.split("\\")
assert(parts.len == 3)
assert(parts[0] == "path")
assert(parts[1] == "to")
assert(parts[2] == "file")

<: "PASS: §10.3.3 escape backslash\n"
