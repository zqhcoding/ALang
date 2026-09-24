#!al
# SPEC 18.6: int() string parsing (strict contract, design-review option (b))
# 0x/0b/0o prefixes parse in their base; a leading "0" is DECIMAL (no
# implicit octal); trailing garbage raises ValueError.

# Decimal
assert(int("42") == 42)
assert(int("-42") == -42)
assert(int("0") == 0)

# Hexadecimal (0x prefix)
assert(int("0xFF") == 255)
assert(int("-0x10") == -16)

# Binary / octal via explicit prefixes
assert(int("0b101") == 5)
assert(int("0o17") == 15)

# Leading "0" is decimal (no implicit octal): classic "0755" permissions case
assert(int("0755") == 755)
assert(int("0777") == 777)
assert(int("08") == 8)
assert(int("09") == 9)
assert(int("017") == 17)

# Only surrounding whitespace is tolerated
assert(int("  42  ") == 42)

# Everything else raises ValueError
for bad : ["12abc", "0z1", "0x", "0o18", "", "1.5"] {
    raised = false
    try {
        int(bad)
    } catch e : ValueError {
        raised = true
    }
    assert(raised, %"int(" + bad + ") must raise ValueError")
}

<: "int string parse contract"
