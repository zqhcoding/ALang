#!al
# Iterator/functional intrinsic battery (SPEC 18.6 iteration section):
# enumerate, zip, map/filter iterator forms, iter/next, reversed, sorted
# (key=/reverse=, stability, new list, original untouched).

# enumerate yields [index, value] pairs, optional start
acc = []
for p : enumerate(["a", "b"]) {
    acc.append(p[0] * 10 + p[1].len)
}
assert(acc[0] == 1 && acc[1] == 11)
acc2 = []
for p : enumerate(["x", "y"], 5) {
    acc2.append(p[0])
}
assert(acc2[0] == 5 && acc2[1] == 6)

# zip yields list tuples up to the shortest input
z = []
for t : zip([1, 2, 3], ["a", "b"]) {
    z.append(t)
}
assert(z.len == 2 && z[0][0] == 1 && z[0][1] == "a" && z[1][0] == 2)

# map / filter intrinsic (iterator forms, coexist with the methods)
function Square(v) {
    return v * v
}
function IsEven(v) {
    return v % 2 == 0
}
m = []
for v : map(Square, [1, 2, 3]) {
    m.append(v)
}
assert(m[0] == 1 && m[1] == 4 && m[2] == 9)
f = []
for v : filter(IsEven, [1, 2, 3, 4]) {
    f.append(v)
}
assert(f[0] == 2 && f[1] == 4)

# iter / next: values then StopIteration
it = iter([7, 8])
assert(next(it) == 7 && next(it) == 8)
ok = false
try {
    next(it)
} catch e {
    ok = true
}
assert(ok, "exhausted iterator must raise StopIteration")

# reversed is an iterator, original unchanged (18.6: unlike arr.reverse())
src = [1, 2, 3]
rv = []
for v : reversed(src) {
    rv.append(v)
}
assert(rv[0] == 3 && rv[1] == 2 && rv[2] == 1)
assert(src[0] == 1 && src[2] == 3, "reversed must not touch the source")

# sorted: new list, original untouched, reverse, key, stability
data = [3, 1, 2]
srt = sorted(data)
assert(srt[0] == 1 && srt[1] == 2 && srt[2] == 3)
assert(data[0] == 3, "sorted must not modify the input")
assert(id(srt) != id(data))
assert(sorted([3, 1, 2], reverse=true)[0] == 3)

function ByLen(w) {
    return w.len
}
ws = ["bb", "a", "ccc"]
r = sorted(ws, key=ByLen)
assert(r[0] == "a" && r[1] == "bb" && r[2] == "ccc")
assert(ws[0] == "bb", "key sort leaves input unchanged")

pairs = [[2, "b"], [1, "a"], [2, "a"]]
function Fst(p) {
    return p[0]
}
sp = sorted(pairs, key=Fst)
assert(sp[0][0] == 1 && sp[1][0] == 2 && sp[1][1] == "b" && sp[2][0] == 2 && sp[2][1] == "a", "stable sort")

# any / all on lists; empty-list contract
assert(any([false, 1]) == true && any([0, false]) == false)
assert(all([1, true]) == true && all([1, 0]) == false)
assert(any([]) == false && all([]) == true)

<: "builtin-iter-battery OK"
