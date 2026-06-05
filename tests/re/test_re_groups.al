import re

// Test capturing groups
m = re.search("(a)(b)(c)", "abc")
assert(m != void)
assert(m.group(0) == "abc")
assert(m.group(1) == "a")
assert(m.group(2) == "b")
assert(m.group(3) == "c")

// Test groups()
gs = m.groups()
assert(gs.len == 3)
assert(gs[0] == "a")
assert(gs[1] == "b")
assert(gs[2] == "c")

// Test start/end/span
s = re.search("world", "hello world")
assert(s != void)
assert(s.start() == 6)
assert(s.end() == 11)
sp = s.span()
assert(sp[0] == 6)
assert(sp[1] == 11)

// Test span with groups
m2 = re.search("(wor)(ld)", "hello world")
assert(m2 != void)
sp0 = m2.span(0)
assert(sp0[0] == 6)
assert(sp0[1] == 11)
sp1 = m2.span(1)
assert(sp1[0] == 6)
assert(sp1[1] == 9)
sp2 = m2.span(2)
assert(sp2[0] == 9)
assert(sp2[1] == 11)

// Test start/end with groups
assert(m2.start(1) == 6)
assert(m2.end(1) == 9)
assert(m2.start(2) == 9)
assert(m2.end(2) == 11)

<: "groups tests passed!\n"
