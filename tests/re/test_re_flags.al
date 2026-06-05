import re

// Test IGNORECASE
m = re.match("hello", "HELLO", re.I)
assert(m != void)
assert(m.group() == "HELLO")

// Without flag, case-sensitive
m2 = re.match("hello", "HELLO")
assert(m2 == void)

// Test MULTILINE
s = re.search("^world", "hello\nworld", re.M)
assert(s != void)
assert(s.group() == "world")

// Without flag, ^ matches only start of string
s2 = re.search("^world", "hello\nworld")
assert(s2 == void)

// Test DOTALL
d = re.search("a.b", "a\nb", re.S)
assert(d != void)
assert(d.group() == "a\nb")

// Without flag, . doesn't match \n
d2 = re.search("a.b", "a\nb")
assert(d2 == void)

// Test combined flags
c = re.search("^hello.world", "HELLO\nWORLD", re.I + re.M + re.S)
assert(c != void)
assert(c.group() == "HELLO\nWORLD")

<: "flags tests passed!\n"
