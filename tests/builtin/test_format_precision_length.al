#!al
# format(x, ".Nf") used a fixed 64-byte buffer and silently truncated high
# precision specs at 63 chars; rendering is sized to the needed length now.
full = format(1.5, ".100f")
assert(full.len == 102)
assert(full.startsWith("1.5000"))
assert(full.endsWith("0"))
assert(format(3.14159, ".2f") == "3.14")
assert(format(255, "x") == "ff")
assert(format(255, "X") == "FF")
assert(format(8, "o") == "10")
assert(format(5, "b") == "101")
# hex/oct/bin results keep their values (and are no longer pooled forever)
assert(hex(255) == "0xff")
assert(oct(8) == "0o10")
assert(bin(5) == "0b101")
<: "format ok"
