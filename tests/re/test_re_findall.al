import re

// Test findall
result = re.findAll("\\d+", "a1b2c3d4")
assert(result.len == 4)
assert(result[0] == "1")
assert(result[1] == "2")
assert(result[2] == "3")
assert(result[3] == "4")

// Test findAll with groups: pattern (.)(.) matches "ab" "12" etc.
rg = re.findAll("(.)(.)", "abcd12")
// Matches: "ab" (groups: "a","b"), "cd" (groups: "c","d"), "12" (groups: "1","2")
assert(rg.len == 3)
assert(rg[0].len == 2)
assert(rg[0][0] == "a")
assert(rg[0][1] == "b")
assert(rg[1][0] == "c")
assert(rg[1][1] == "d")
assert(rg[2][0] == "1")
assert(rg[2][1] == "2")

// Test findAll no match
empty = re.findAll("xyz", "hello")
assert(empty.len == 0)

// Test findIter (lazy iterator: consumed by for-in, no .len or indexing)
fi = re.findIter("\\d+", "a1b2c3")
assert(type(fi).name == "iterator")
fiCount = 0
firstGroup = ""
for m : fi {
  if fiCount == 0 {
    firstGroup = m.group()
  }
  fiCount += 1
}
assert(fiCount == 3)
assert(firstGroup == "1")

<: "findAll/findIter tests passed!\n"
