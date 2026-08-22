# Test re.findIter - SPEC 12.3.1
import re

# findIter returns list of Match objects
matches = re.findIter("\\d+", "a1b2c3")
assert(type(matches).name == "list")
assert(matches.len == 3)

# Each item is a Match object (not just a string)
m0 = matches[0]
assert(m0 != void)
assert(m0.group() == "1")

m1 = matches[1]
assert(m1.group() == "2")

m2 = matches[2]
assert(m2.group() == "3")

# findIter with no matches returns empty list
empty = re.findIter("xyz", "hello world")
assert(type(empty).name == "list")
assert(empty.len == 0)

# findIter with overlapping potential (greedy)
# Pattern . matches all chars; with DOTALL also matches newlines
all_matches = re.findIter(".", "abc", re.S)
assert(all_matches.len == 3)

# findIter with capturing groups
grouped = re.findIter("(\\w)(\\d)", "a1b2c3")
assert(grouped.len == 3)
g0 = grouped[0]
assert(g0.group(0) == "a1")
assert(g0.group(1) == "a")
assert(g0.group(2) == "1")

# findIter with anchors - global match
starts = re.findIter("^\\w", "abc\ndef\nghi", re.M)
assert(starts.len == 3)
assert(starts[0].group() == "a")
assert(starts[1].group() == "d")
assert(starts[2].group() == "g")

# findIter on empty pattern
empty_p = re.findIter("", "abc")
# Empty pattern matches at each position; impl-defined behavior
assert(type(empty_p).name == "list")

# findIter with flags
ic = re.findIter("hello", "Hello hello HELLO", re.I)
assert(ic.len == 3)

# Verify start positions advance
positions = re.findIter("x", "axbxcx")
assert(positions.len == 3)
# Each match should be at different positions
p0 = positions[0].start()
p1 = positions[1].start()
p2 = positions[2].start()
assert(p0 < p1)
assert(p1 < p2)

print("test_re_finditer: PASS")
