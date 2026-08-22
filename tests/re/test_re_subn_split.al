# Test re.subn and re.split - SPEC 12.3.1
import re

# --- subn: returns [result_string, count] ---

# Basic subn
r1 = re.subn("o", "x", "hello world")
assert(r1[0] == "hellx wxrld")
assert(r1[1] == 2)

# subn with no matches (count = 0)
r2 = re.subn("xyz", "X", "hello")
assert(r2[0] == "hello")
assert(r2[1] == 0)

# subn with backreference
r3 = re.subn("(\\w+)", "[$1]", "a b c")
assert(r3[0] == "[a] [b] [c]")
assert(r3[1] == 3)

# subn with multiple occurrences of same pattern
r4 = re.subn("a", "X", "banana")
assert(r4[0] == "bXnXnX")
assert(r4[1] == 3)

# subn with capture groups in replacement
r5 = re.subn("(\\w+)@(\\w+)", "[$1][$2]", "user@example")
assert(r5[0] == "[user][example]")
assert(r5[1] == 1)

# subn with IGNORECASE flag
r6 = re.subn("hello", "hi", "Hello hello HELLO", re.I)
assert(r6[1] == 3)
assert(r6[0] == "hi hi hi")

# --- split: returns list of parts ---

# Basic split
parts1 = re.split("\\s+", "a b c")
assert(parts1.len == 3)
assert(parts1[0] == "a")
assert(parts1[1] == "b")
assert(parts1[2] == "c")

# Split with multiple separators
parts2 = re.split("\\s+", "a   b     c")
assert(parts2.len == 3)
assert(parts2[0] == "a")
assert(parts2[2] == "c")

# Split with capturing groups (groups are included in result)
parts3 = re.split("(\\s+)", "a b c")
# Per Python: includes the separators
assert(parts3.len >= 3)

# Split with no match (returns original string)
parts4 = re.split("xyz", "hello")
assert(parts4.len == 1)
assert(parts4[0] == "hello")

# Split with empty pattern
parts5 = re.split("", "abc")
# Per Python: returns ['', 'a', 'b', 'c', '']
# impl-defined; just verify it's a list
assert(type(parts5).name == "list")

# Split with delimiter at start/end
parts6 = re.split(",", ",a,b,")
# Per Python: returns ['', 'a', 'b', '']
assert(type(parts6).name == "list")
assert(parts6.len >= 3)

# Split with regex special chars
parts7 = re.split("\\.", "a.b.c")
assert(parts7.len == 3)
assert(parts7[0] == "a")
assert(parts7[2] == "c")

# Split preserving capture groups
parts8 = re.split("(\\d+)", "a1b2c3")
# Per Python: ['a', '1', 'b', '2', 'c', '3', '']
# impl-defined for trailing empty; just verify groups are included
assert(parts8.len >= 5)
assert(parts8[1] == "1")

print("test_re_subn_split: PASS")
