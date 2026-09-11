# SPEC §12.3.1: re edge cases - findAll, sub backrefs, split captured groups, fullMatch
import re

# Test 1: findAll without capture groups returns list[str]
result = re.findAll("\\d+", "a1b2c3")
assert(result.len == 3, "findAll should return 3 matches, got: " + str(result.len))
assert(result[0] == "1")
assert(result[2] == "3")

# Test 2: findAll with capture groups returns list[list[str]]
result = re.findAll("(\\w+)=(\\d+)", "a=1 b=2")
assert(result.len == 2, "findAll with groups should return 2 matches, got: " + str(result.len))
assert(result[0][0] == "a")
assert(result[0][1] == "1")
assert(result[1][0] == "b")
assert(result[1][1] == "2")

# Test 3: findAll with no match returns empty list
result = re.findAll("xyz", "abc")
assert(result.len == 0)

# Test 4: sub with backreferences ($1, $2)
result = re.sub("(\\w+)@(\\w+)", "[$1][$2]", "user@example")
assert(result == "[user][example]", "sub with backrefs, got: " + str(result))

# Test 5: sub with no match returns original text
result = re.sub("xyz", "abc", "hello world")
assert(result == "hello world", "sub no match should return original, got: " + str(result))

# Test 6: sub global replacement (all occurrences)
result = re.sub("\\d", "X", "a1b2c3")
assert(result == "aXbXcX", "sub should replace all, got: " + str(result))

# Test 7: split with captured groups (Python-style - groups included)
result = re.split("(,)", "a,b,c")
assert(result.len == 5, "split with group should include separators, got len: " + str(result.len))
assert(result[0] == "a")
assert(result[1] == ",")
assert(result[2] == "b")

# Test 8: fullMatch - entire string must match
assert(re.fullMatch("hello", "hello") != void, "fullMatch should succeed for full match")
assert(re.fullMatch("hello", "hello world") == void, "fullMatch should fail for partial")
assert(re.fullMatch("", "") != void, "fullMatch empty pattern on empty string should match")
assert(re.fullMatch("", "x") == void, "fullMatch empty pattern on non-empty should fail")

# Test 9: search finds first match anywhere
m = re.search("world", "hello world")
assert(m != void)
assert(m.group() == "world")
assert(m.start() == 6, "search start should be 6, got: " + str(m.start()))
assert(m.end() == 11)

# Test 10: match anchors at start
m = re.match("hello", "hello world")
assert(m != void)
assert(m.end() == 5)  # match only covers "hello"

# Test 11: match fails if not at start
m = re.match("world", "hello world")
assert(m == void, "match should fail when pattern not at start")

# Test 12: span returns [start, end]
m = re.search("lo", "hello")
span = m.span()
assert(span[0] == 3, "span start should be 3, got: " + str(span[0]))
assert(span[1] == 5, "span end should be 5, got: " + str(span[1]))

# Test 13: start/end with group index
m = re.search("(\\w+)@(\\w+)", "user@example")
assert(m.start(1) == 0, "group 1 start should be 0")
assert(m.end(1) == 4, "group 1 end should be 4")
assert(m.start(2) == 5, "group 2 start should be 5")
assert(m.end(2) == 12, "group 2 end should be 12")

# Test 14: flags combination
flags = re.I + re.M + re.S
assert(flags == 7, "I+M+S should be 7, got: " + str(flags))

# Test 15: IGNORECASE alias
assert(re.I == re.IGNORECASE)
assert(re.M == re.MULTILINE)
assert(re.S == re.DOTALL)
assert(re.A == re.ASCII)

print("test_re_edge_cases: all tests passed")
