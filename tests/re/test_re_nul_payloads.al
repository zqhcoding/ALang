#!al
# Guard: the re module hands pattern and text to the engine as (pointer,
# length) pairs, so an embedded NUL participates in matching instead of
# truncating the input at the first U+0000; the outputs (match text, subject
# mirror, findAll/split fragments, sub results) are length-carried the same
# way, so NUL-carrying input round-trips through every output shape.

import re

pat = "b.c"
text = "ab\x00cd"
m = re.search(pat, text)
assert(m != void, "search must match across an embedded NUL")
assert(m.start() == 1, %"unexpected match start {m.start()}")
assert(m.end() == 4, %"unexpected match end {m.end()}")
assert(m.group(0).len == 3, %"the match text must carry the NUL, saw len {m.group(0).len}")
assert(m.string.len == 5, %"the subject mirror must keep the NUL, saw len {m.string.len}")

mm = re.match("a\x00b", "a\x00b")
assert(mm != void, "match accepts a NUL in the pattern and anchors on it")
fm = re.fullMatch("a\x00b", "a\x00b")
assert(fm != void, "fullMatch spans the embedded NUL")

assert(re.findAll("x", "x\x00x").len == 2, "findAll finds both sides of the NUL")
parts = re.split("\x00", "a\x00b")
assert(parts.len == 2, %"split must cut at the NUL, saw {parts.len}")
assert(parts[0] == "a" && parts[1] == "b", "split fragments stay intact")

replaced = re.sub("\x00", "-", "a\x00b")
assert(replaced == "a-b", %"sub must see the NUL as a match, saw {replaced}")
pair = re.subn("\x00", "-", "a\x00b")
assert(pair[1] == 1, %"subn counts the NUL match once, saw {pair[1]}")

r = re.compile("\x00")
hit = r.search("a\x00b")
assert(hit != void, "the compiled object matches across the NUL")
assert(hit.start() == 1, %"compiled search lands on the NUL, saw {hit.start()}")
assert(r.findAll("a\x00b").len == 1, "compiled findAll sees exactly one NUL")

n = 0
for hit : re.findIter("x", "x\x00x") {
  assert(hit.group(0) == "x", "findIter match text stays intact")
  n += 1
}
assert(n == 2, %"findIter yields both sides of the NUL, saw {n}")

print("re NUL payload guard complete")
