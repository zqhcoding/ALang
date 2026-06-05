import re

// Test compile
r = re.compile("\\d+")
assert(r != void)

// Test compiled search
s = r.search("abc123def")
assert(s != void)
assert(s.group() == "123")

// Test compiled match
m = r.match("456abc")
assert(m != void)
assert(m.group() == "456")

m2 = r.match("abc456")
assert(m2 == void)

// Test compiled findall
fa = r.findall("a1b2c3")
assert(fa.len == 3)
assert(fa[0] == "1")
assert(fa[1] == "2")
assert(fa[2] == "3")

// Test compiled sub
r2 = re.compile("o")
sr = r2.sub("x", "hello world")
assert(sr == "hellx wxrld")

// Test compiled split
r3 = re.compile("\\s+")
sp = r3.split("a b   c d")
assert(sp.len == 4)
assert(sp[0] == "a")
assert(sp[1] == "b")
assert(sp[2] == "c")
assert(sp[3] == "d")

<: "compile tests passed!\n"
