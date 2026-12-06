#!al
# enumerate/zip/map are lazy iterators per SPEC 15.2. enumerate start must
# be an int (the old path silently read a non-int slot as 0); map accepts
# multiple lists (map(fn, *arrs)); zip stops at the shortest source.
# enumerate over a list
pairs = []
for p : enumerate(["a", "b"], 10) {
    pairs.append(p)
}
assert(pairs.len == 2)
assert(pairs[0][0] == 10 && pairs[0][1] == "a")
assert(pairs[1][0] == 11 && pairs[1][1] == "b")

# zip shortest-wins
zipped = []
for t : zip([1, 2, 3], ["a", "b"]) {
    zipped.append(t)
}
assert(zipped.len == 2)
assert(zipped[0][0] == 1 && zipped[0][1] == "a")

# map over two lists (element-wise, shortest wins)
function combine(x, y) {
    return x * 10 + y
}
mapped = []
for r : map(combine, [1, 2], [3, 4, 5]) {
    mapped.append(r)
}
assert(mapped.len == 2)
assert(mapped[0] == 13)
assert(mapped[1] == 24)

# lazy pipelines compose
function double(x) {
    return x * 2
}
composed = []
for r : map(double, map(double, [1, 2, 3])) {
    composed.append(r)
}
assert(composed.len == 3)
assert(composed[2] == 12)
<: "lazy iter ok"
