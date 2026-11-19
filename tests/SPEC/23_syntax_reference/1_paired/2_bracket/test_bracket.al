#!al
# SPEC 23.3.2: `[]` -- list literals, subscript, slices; distinct from (expr) grouping

# list literals: multi-element, single element, empty, nested
a = [1, 2, 3]
assert(a.len == 3)
single = [42]
assert(single.len == 1 && single[0] == 42)
empty = []
assert(empty.len == 0)
nested = [[1, 2], [3, 4]]
assert(nested.len == 2 && nested[1][0] == 3)

# subscript access: 0-based index, negative index counts from the end
assert(a[0] == 1 && a[1] == 2 && a[2] == 3)
assert(a[-1] == 3)
assert(a[-2] == 2)

# slice syntax [start:end] and [start:end:step]
s1 = a[1:3]
assert(s1.len == 2 && s1[0] == 2 && s1[1] == 3)
s2 = a[0:3:2]
assert(s2.len == 2 && s2[0] == 1 && s2[1] == 3)

# omitted bounds: [:end], [start:], [::-1]
head = a[:2]
assert(head.len == 2 && head[0] == 1 && head[1] == 2)
tail = a[1:]
assert(tail.len == 2 && tail[0] == 2 && tail[1] == 3)
rev = a[::-1]
assert(rev.len == 3 && rev[0] == 3 && rev[2] == 1)

# start/end/step may be expressions
i = 1
j = 3
k = 1
window = a[i:j:k]
assert(window.len == 2 && window[0] == 2 && window[1] == 3)

# slices never raise on out-of-range: they truncate
assert(a[99:].len == 0)
assert(a[2:99].len == 1)

# [42] is a single-element list; (42) is expression grouping
v = (42)
assert(v == 42)
assert(type(v) == type(1))
assert(single.len == 1)

<: "PASS: §23.3.2 square brackets"
