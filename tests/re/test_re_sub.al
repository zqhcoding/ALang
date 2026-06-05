import re

// Test sub
result = re.sub("o", "x", "hello world")
assert(result == "hellx wxrld")

// Test sub with backreference
r2 = re.sub("(\\w+)", "[$1]", "a b c")
assert(r2 == "[a] [b] [c]")

// Test sub no match
r3 = re.sub("xyz", "X", "hello")
assert(r3 == "hello")

// Test subn
sn = re.subn("o", "x", "hello world")
assert(sn.len == 2)
assert(sn[0] == "hellx wxrld")
assert(sn[1] == 2)

// Test split
sp = re.split("\\s+", "a b   c d")
assert(sp.len == 4)
assert(sp[0] == "a")
assert(sp[1] == "b")
assert(sp[2] == "c")
assert(sp[3] == "d")

// Test split with groups
sp2 = re.split("( )", "a b c")
assert(sp2.len == 5)
assert(sp2[0] == "a")
assert(sp2[1] == " ")
assert(sp2[2] == "b")
assert(sp2[3] == " ")
assert(sp2[4] == "c")

<: "sub/split tests passed!\n"
