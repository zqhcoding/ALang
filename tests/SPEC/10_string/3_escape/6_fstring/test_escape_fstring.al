#!al

# SPEC 10.3.6: Escape sequences in formatted strings

name = "test"
result = %"value={name}\nnext line"
assert(result == "value=test\nnext line")

# Verify the newline is present
assert(result.find("\n") == 10)
parts = result.split("\n")
assert(parts[0] == "value=test")
assert(parts[1] == "next line")

<: "PASS: §10.3.6 escape fstring\n"
