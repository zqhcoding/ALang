# Test re.match/fullMatch/search - SPEC 12.3.1
import re

# --- match: anchors at start of string ---

# Match at start
m1 = re.match("hello", "hello world")
assert(m1 != void)
assert(m1.group() == "hello")

# Match fails when not at start
m2 = re.match("world", "hello world")
assert(m2 == void)

# Match with anchors
m3 = re.match("^hello", "hello world")
assert(m3 != void)
assert(m3.group() == "hello")

# Match with capturing group
m4 = re.match("(\\w+)@(\\w+)", "user@example.com")
assert(m4 != void)
assert(m4.group(0) == "user@example")
assert(m4.group(1) == "user")
assert(m4.group(2) == "example")

# Match with no groups
m5 = re.match("abc", "abcdef")
assert(m5 != void)
assert(m5.group() == "abc")

# Match with empty pattern matches empty string
m6 = re.match("", "hello")
assert(m6 != void)
assert(m6.group() == "")

# Match with alternation
m7 = re.match("cat|dog", "dog")
assert(m7 != void)
assert(m7.group() == "dog")

m8 = re.match("cat|dog", "bird")
assert(m8 == void)

# --- fullMatch: must match entire string ---

# Full match
fm1 = re.fullMatch("hello", "hello")
assert(fm1 != void)
assert(fm1.group() == "hello")

# Full match fails when string has extra content
fm2 = re.fullMatch("hello", "hello world")
assert(fm2 == void)

# Full match with groups
fm3 = re.fullMatch("(\\w+)@(\\w+)", "user@example")
assert(fm3 != void)
assert(fm3.group(1) == "user")
assert(fm3.group(2) == "example")

# Full match with empty string
fm4 = re.fullMatch("", "")
assert(fm4 != void)

fm5 = re.fullMatch("", "x")
assert(fm5 == void)

# --- search: find anywhere in string ---

# Search finds pattern at any position
s1 = re.search("world", "hello world")
assert(s1 != void)
assert(s1.group() == "world")

# Search with capturing group
s2 = re.search("(\\d+)", "abc123def")
assert(s2 != void)
assert(s2.group(1) == "123")

# Search not found returns void
s3 = re.search("xyz", "hello world")
assert(s3 == void)

# Search finds first occurrence
s4 = re.search("o", "foo bar")
assert(s4 != void)
assert(s4.group() == "o")

# Search with multiline text
s5 = re.search("line2", "line1\nline2\nline3")
assert(s5 != void)
assert(s5.group() == "line2")

# --- flags ---

# IGNORECASE
mi = re.match("hello", "HELLO", re.I)
assert(mi != void)
assert(mi.group() == "HELLO")

# MULTILINE
mm = re.search("^world", "hello\nworld", re.M)
assert(mm != void)
assert(mm.group() == "world")

# DOTALL
ms = re.search("a.b", "a\nb", re.S)
assert(ms != void)
assert(ms.group() == "a\nb")

# Combined flags: I + M + S
mc = re.search("^hello", "HELLO\nworld", re.I + re.M)
assert(mc != void)

print("test_re_match: PASS")
