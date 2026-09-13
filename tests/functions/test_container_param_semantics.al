#!al
# Pin: container parameters are passed by reference -- mutations made inside
# the function are visible to the caller. SPEC 6.2.3 declares value semantics
# for scalars only and 6.2.4 only reads a list; the reference semantics for
# containers is unspecified and pinned here (ambiguity recorded in
# reviews/issues/ with a ruling proposal).

function AppendItem(l) {
    l.append(99)
    l[0] = 5
    return l.len
}

arr = [1, 2]
n = AppendItem(arr)
assert(n == 3, "function sees the appended length")
assert(str(arr) == "[5, 2, 99]", "caller observes in-place mutations, got " + str(arr))

function SetKey(d) {
    d["k"] = 2
    d["new"] = 3
}
d2 = {"k": 1}
SetKey(d2)
assert(d2["k"] == 2 && d2["new"] == 3, "dict mutations visible to caller")

# scalars stay value-passed (SPEC 6.2.3)
function Bump(v) {
    v = v + 1
    return v
}
original = 5
r = Bump(original)
assert(r == 6 && original == 5, "scalar reassignment does not affect the caller")

<: "PASS: container param semantics"
