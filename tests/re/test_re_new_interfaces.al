# SPEC §12.3.1: re new interfaces - escape, purge, X flag, groupDict, .re, .string, .pattern, .flags
# TODO: impl pending - all tests RED until new interfaces are implemented
import re

# Test 1: re.escape escapes special characters
escaped = re.escape("a.b*c+d(e)")
assert(escaped.contains("\\"), "escape should add backslashes before special chars")

# Test 2: re.escape for safe literal pattern
literal = re.escape("file.txt")
# Escaped "file.txt" can be used as a pattern to match literal "file.txt"
parts = re.split(re.escape("."), "file.txt.tar.gz")
assert(parts.len == 4, "split by escaped dot should produce 4 parts, got: " + str(parts.len))
assert(parts[0] == "file")
assert(parts[3] == "gz")

# Test 3: re.purge clears cache (should not throw)
re.purge()  # no-op if nothing cached; should not throw

# Test 4: re.X (VERBOSE flag) allows comments and whitespace in pattern.
# Python semantics: pattern whitespace/#-comments are stripped, so the
# pattern "hello #comment\n world" matches literal text "helloworld".
pattern = "hello  # this is a comment\n world"
m = re.search(pattern, "helloworld", re.X)
assert(m != void, "VERBOSE flag should allow comments and whitespace in pattern")

# Test 5: m.re attribute returns the compiled RegexObject
r = re.compile("test")
m = r.search("this is a test")
# m.re should return the RegexObject that produced this match
assert(m.re != void, "m.re should return RegexObject")
assert(m.re.pattern == "test", "m.re.pattern should be 'test'")

# Test 6: m.string returns the matched string
assert(m.string == "this is a test", "m.string should return original text")

# Test 7: r.pattern and r.flags attributes
r = re.compile("hello(\\w+)", re.I + re.M)
assert(r.pattern == "hello(\\w+)", "r.pattern should return pattern string")
assert(r.flags == re.I + re.M, "r.flags should return combined flags")

# Test 8: m.groupDict (named groups - uses numeric keys for now)
m = re.search("(a)(b)(c)", "abc")
gd = m.groupDict()
assert(type(gd).name == "dict", "groupDict should return dict")

# Test 9: re.split with trailing empty elements (Python-style)
result = re.split(",", ",a,b,")
assert(result.len == 4, "split with leading/trailing delimiter should produce 4 elements, got: " + str(result.len))
assert(result[0] == "", "first element should be empty string")
assert(result[3] == "", "last element should be empty string")

# Test 10: re.split with empty pattern
result = re.split("", "abc")
assert(result.len == 5, "split with empty pattern on 'abc' should produce 5 elements, got: " + str(result.len))
# Python returns ['', 'a', 'b', 'c', '']

print("test_re_new_interfaces: all tests passed")
