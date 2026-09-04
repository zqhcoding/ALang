# Test re.findIter - SPEC 12.3.1
import re

# findIter returns a lazy iterator of Match objects (SPEC 12.3.1: consumed
# by for-in; no .len, no random access)
matches = re.findIter("\\d+", "a1b2c3")
assert(type(matches).name == "iterator")

vals = []
count = 0
groups0 = []
for m : matches {
  count += 1
  vals.append(m.group())
  groups0.append(m.group(0))
}
assert(count == 3)
assert(vals[0] == "1")
assert(vals[1] == "2")
assert(vals[2] == "3")
assert(groups0[0] == "1")

# Exhausted iterator yields nothing more
again = 0
for m : matches {
  again += 1
}
assert(again == 0)

# findIter with no matches yields nothing
emptyCount = 0
for m : re.findIter("xyz", "hello world") {
  emptyCount += 1
}
assert(emptyCount == 0)

# findIter with overlapping potential (greedy)
# Pattern . matches all chars; with DOTALL also matches newlines
allCount = 0
for m : re.findIter(".", "abc", re.S) {
  allCount += 1
}
assert(allCount == 3)

# findIter with capturing groups
gc = 0
for g : re.findIter("(\\w)(\\d)", "a1b2c3") {
  assert(g.group(0) == "a1" || g.group(0) == "b2" || g.group(0) == "c3")
  assert(g.group(1) != void)
  assert(g.group(2) != void)
  gc += 1
}
assert(gc == 3)

# findIter with anchors - global match
startsCount = 0
firstChar = ""
for m : re.findIter("^\\w", "abc\ndef\nghi", re.M) {
  if startsCount == 0 {
    firstChar = m.group()
  }
  startsCount += 1
}
assert(startsCount == 3)
assert(firstChar == "a")

# findIter on empty pattern: still an iterator
assert(type(re.findIter("", "abc")).name == "iterator")

# findIter with flags
icCount = 0
for m : re.findIter("hello", "Hello hello HELLO", re.I) {
  icCount += 1
}
assert(icCount == 3)

# Verify start positions advance
prevStart = -1
posCount = 0
for m : re.findIter("x", "axbxcx") {
  s = m.start()
  assert(s > prevStart)
  prevStart = s
  posCount += 1
}
assert(posCount == 3)

# Lazy evaluation: creating the iterator runs no matches; text is snapshotted
it = re.findIter("z", "zzz")
assert(type(it).name == "iterator")

print("test_re_finditer: PASS")
