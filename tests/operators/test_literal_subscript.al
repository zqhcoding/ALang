#!al
# Regression guard for Issue 1: literal postfix subscript/slice.
# SPEC line 20 documents [ ] as both array literal and subscript access.
# EXPECTED-FAIL until parser is fixed (see reviews/issues/issue_1_open_parser_20260816.md).

a = [10, 20, 30][1]
assert(a == 20)

b = [10, 20, 30][0] + 5
assert(b == 15)

c = {"k": 1}["k"]
assert(c == 1)

d = [1, 2, 3][0:2]
assert(d.len == 2 && d[0] == 1)

e = "abcdef"[0]
assert(e == "a")

<: "PASS: literal postfix subscript/slice"
exit(0)