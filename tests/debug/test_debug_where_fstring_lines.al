#!al
# Regression: f-string interpolation sub-tokens must carry the real source
# line number. Previously every `{...}` interpolation token got line 1, so
# debug.where() frames captured from inside an interpolation reported line 1.
import debug

key = "lineno"

# Single-line f-string at module level; interpolation sits on line 10.
m = %"m = {debug.where()[0][key]}"
assert(m == "m = 10")

# Single-line f-string inside a function body.
function InFn() {
    ret = %"fn = {debug.where()[0][key]}"
    return ret
}
a = InFn()
assert(a == "fn = 15")

# Multi-line f-string literal; interpolation on the second physical line (24).
function MultiFn() {
    ret = %"multi
start = {debug.where()[0][key]}
end"
    return ret
}
b = MultiFn()
assert(b.contains("start = 24"))

# Subscript expression inside the interpolation span.
key2 = "lineno"
function SubFn() {
    fs = %"sub = {debug.where()[0][key2]}"
    return fs
}
c = SubFn()
assert(c == "sub = 34")

# A runtime error thrown inside an interpolation reports the exact source
# line (and a column inside the interpolation region), not line 1.
catchTarget = 1
msg = ""
try {
    got = %"boom = {1 / (catchTarget - 1)}"
} catch e {
    msg = str(e)
}
parts = msg.split(":")
errLine = int(parts[len(parts)-4])
errCol = int(parts[len(parts)-3])
assert(errLine == 45)
assert(errCol > 5)
print("test_debug_where_fstring_lines: PASS line=" + str(errLine) + " col=" + str(errCol))