#!al
# sorted() and list.sort() must rank mixed lists identically. sorted() used
# a ToString string-compare fallback while sort() ranked by type order
# (int < float < string < bool), so the two disagreed on mixed input.
src = ["b", 1, "a", true, 2.5]
a = sorted(src)
b = ["b", 1, "a", true, 2.5]
b.sort()
assert(a.len == b.len)
for i : range(a.len) {
    assert(type(a[i]).name == type(b[i]).name)
    assert(str(a[i]) == str(b[i]))
}
# Expected rank order: numbers first (1 < 2.5), then strings ("a" < "b"), then bool
assert(str(a[0]) == "1")
assert(str(a[1]) == "2.5")
assert(str(a[2]) == "a")
assert(str(a[3]) == "b")
assert(str(a[4]) == "true")
# reverse agrees too
c = sorted(src, void, true)
assert(str(c[0]) == "true")
<: "sorted/sort consistent"
