# Test Match object methods - SPEC 12.3.1
import re

# --- group ---

# group(0) returns the entire match
m = re.search("world", "hello world")
assert(m.group(0) == "world")
# group() with no arg = group(0)
assert(m.group() == "world")

# group with capturing groups
m2 = re.search("(\\w+)@(\\w+)", "user@example")
assert(m2.group(0) == "user@example")
assert(m2.group(1) == "user")
assert(m2.group(2) == "example")

# group(idx) for non-existent group returns void
r1 = m2.group(99)
assert(r1 == void)

# group(0) is always the full match
r2 = m2.group(0)
assert(r2 == "user@example")

# --- groups ---

# groups() returns list of all capture groups (excluding group 0)
gs1 = m.groups()
assert(type(gs1).name == "list")
assert(gs1.len == 0)  # no capture groups in "world" pattern

gs2 = m2.groups()
assert(gs2.len == 2)
assert(gs2[0] == "user")
assert(gs2[1] == "example")

# groups with optional (non-matched) group returns void for that group
m3 = re.search("(a)(b)?(c)", "ac")
gs3 = m3.groups()
assert(gs3.len == 3)
assert(gs3[0] == "a")
assert(gs3[1] == void)  # optional group didn't match
assert(gs3[2] == "c")

# --- start/end/span ---

# Basic start/end
m4 = re.search("world", "hello world")
s = m4.start()
e = m4.end()
assert(s == 6)
assert(e == 11)

# span returns [start, end]
sp = m4.span()
assert(sp[0] == 6)
assert(sp[1] == 11)

# start/end with group index
m5 = re.search("(\\w+)@(\\w+)", "user@example")
assert(m5.start(0) == 0)
assert(m5.end(0) == 12)
assert(m5.start(1) == 0)
assert(m5.end(1) == 4)
assert(m5.start(2) == 5)
assert(m5.end(2) == 12)

# span with group index
sp1 = m5.span(1)
assert(sp1[0] == 0)
assert(sp1[1] == 4)

# start/end for unmatched group returns -1 (per Python convention)
m6 = re.search("(a)(b)?(c)", "ac")
assert(m6.start(1) == 0)
assert(m6.end(1) == 1)
# Group 2 (optional, didn't match)
r3 = m6.start(2)
r4 = m6.end(2)
# Per Python: returns -1 for unmatched groups
assert(r3 == -1 || r3 == void)
assert(r4 == -1 || r4 == void)

# span for unmatched group
sp2 = m6.span(2)
assert(sp2[0] == -1 || sp2[0] == void)
assert(sp2[1] == -1 || sp2[1] == void)

# --- start/end/span with no args (default to group 0) ---

assert(m4.start() == 6)
assert(m4.end() == 11)
sp_def = m4.span()
assert(sp_def[0] == 6)
assert(sp_def[1] == 11)

# --- group with no args default to group 0 ---

assert(m.group() == m.group(0))

print("test_re_match_obj: PASS")
