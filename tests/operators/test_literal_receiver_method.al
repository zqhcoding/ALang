#!al
# Regression guard for Issue 0: string-literal receiver method/attribute access.
# SPEC §9.6 documents `"a,b,c".split(",")` and `"aaa".replace("a","b")`.
# EXPECTED-FAIL until parser is fixed (see reviews/issues/issue_0_open_parser_20260816.md).

s = "a,b,c"
result = s.split(",")
assert(result.len == 3)
assert(result[0] == "a")
assert(result[1] == "b")

assert("aaa".replace("a", "b") == "bbb")
assert("hello world".find("world") == 6)
assert("  hi  ".trim() == "hi")
assert("abc".upper() == "ABC")
assert("abc".contains("b"))
assert("abc".startsWith("a"))
assert("abc".endsWith("c"))
assert("abc".len == 3)
assert("abc".slice(0, 2) == "ab")

<: "PASS: literal-receiver string methods"
exit(0)