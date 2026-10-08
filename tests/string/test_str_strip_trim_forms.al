# Test: strip/lstrip/rstrip no-arg whitespace trimming (with-arg prefix/suffix
# stripping unchanged; trim() semantics reused for the whitespace set)

s = "  hello  "

# No-arg forms
assert(s.strip() == "hello", "strip() trims both ends, got [" + s.strip() + "]")
assert(s.lstrip() == "hello  ", "lstrip() trims the left end, got [" + s.lstrip() + "]")
assert(s.rstrip() == "  hello", "rstrip() trims the right end, got [" + s.rstrip() + "]")
assert(s.trim() == "hello", "trim() unchanged")

# All-whitespace and empty strings
assert("   \t\n ".strip() == "", "strip() of all-whitespace is empty")
assert("".strip() == "", "strip() of empty is empty")
assert("  x".lstrip() == "x", "lstrip() all-whitespace-right")
assert("x  ".rstrip() == "x", "rstrip() all-whitespace-left")

# With-arg forms unchanged (prefix/suffix stripping)
assert("hello.py".strip("hello.") == "py", "strip(prefix) still strips a prefix")
assert("hello.py".rstrip(".py") == "hello", "rstrip(suffix) still strips a suffix")
assert("abc".lstrip("ab") == "c", "lstrip(prefix) strips a prefix")
assert("abc".strip("zz") == "abc", "strip(prefix) unmatched keeps the string")
assert("abc".rstrip("zz") == "abc", "rstrip(suffix) unmatched keeps the string")

# Alias rejects stay
ok = false
try {
    "x".rStrip()
} catch e {
    ok = type(e).name == "AttributeError"
}
assert(ok, "rStrip alias still rejected")

<: "PASS test_str_strip_trim_forms"
