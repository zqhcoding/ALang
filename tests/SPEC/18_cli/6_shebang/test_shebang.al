#!al
# Test: shebang (#!al) syntax
# The first line #!al is the shebang identifier.
# This file uses it; verify normal execution works.

x = 42
assert(x == 42)

<: "PASS: shebang syntax — file with #!al header executes correctly\n"
