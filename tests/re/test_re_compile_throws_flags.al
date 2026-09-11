# SPEC §12.3.1: re.compile throws RegexError; flags preserved; findIter iterator; empty pattern
import re

# Test 1: compile invalid pattern throws RegexError (was returning void)
try {
  re.compile("(unclosed")
  assert(false, "compile('(unclosed') should throw RegexError")
} catch e : RegexError {
  assert(e.pattern == "(unclosed")
  assert(e.position >= 0)
} catch e {
  assert(false, "should throw RegexError, got: " + type(e).name)
}

# Test 2: compile with flags preserves flags (fix bug: __flags was always 0)
r = re.compile("hello", re.I)
assert(r.flags == re.I, "compiled regex should preserve flags, got: " + str(r.flags))

# Test 3: compiled regex with re.I matches case-insensitive
r = re.compile("hello", re.I)
m = r.match("HELLO")
assert(m != void, "re.compile with re.I should match case-insensitive")

# Test 4: re.sub with flags parameter is effective (fix bug: flags were silently 0)
result = re.sub("hello", "hi", "Hello HELLO hello", re.I)
assert(result == "hi hi hi", "re.sub with re.I should replace all case variants, got: " + str(result))

# Test 5: re.subn with flags parameter
result = re.subn("hello", "hi", "Hello hello HELLO", re.I)
assert(result[0] == "hi hi hi", "subn result should be 'hi hi hi', got: " + result[0])
assert(result[1] == 3, "subn count should be 3, got: " + str(result[1]))
# Test 6: empty pattern match returns Match, group() returns "" (fix bug: was void)
m = re.match("", "hello")
assert(m != void, "empty pattern should match")
assert(m.group() == "", "empty pattern group() should be '', got: " + m.group())

# Test 7: optional unmatched group returns void (fix bug: was returning "")
m = re.search("(a)(b)?(c)", "ac")
assert(m.group(1) == "a")
assert(type(m.group(2)).name == "void", "optional unmatched group should be void, got: " + type(m.group(2)).name)
assert(m.group(3) == "c")

# Test 8: m.groups() returns void for unmatched groups (fix bug: was returning "")
gs = m.groups()
assert(gs[0] == "a")
assert(type(gs[1]).name == "void", "groups() unmatched should be void, got: " + type(gs[1]).name)
assert(gs[2] == "c")

# Test 9: groups() with default
gs = m.groups("default")
assert(gs[1] == "default", "groups with default should replace void")

# Test 10: re.escape escapes special characters
escaped = re.escape("a.b*c+d")
assert(escaped == "a\\.b\\*c\\+d", "escape should escape special chars, got: " + str(escaped))

# Test 11: RegexObject pattern and flags attributes
r = re.compile("test\\d+", re.I + re.M)
assert(r.pattern == "test\\d+", "pattern attr should return pattern string")
assert(r.flags == re.I + re.M, "flags attr should return flags")

# Test 12: type mismatch throws TypeError
try {
  re.match(42, "text")
  assert(false, "re.match(42, ...) should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

print("test_re_compile_throws_flags: all tests passed")
