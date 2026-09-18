#!al
# List slicing battery (SPEC 9.7 slice rules apply to lists): default bounds
# per step sign, negative indexes, negative step, out-of-range clamping in
# both directions, step=0 rejection, new-list identity.

function ListEq(x, y) {
    if x.len != y.len {
        return false
    }
    i = 0
    while i < x.len {
        if x[i] != y[i] {
            return false
        }
        i += 1
    }
    return true
}

a = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9]

# plain
assert(ListEq(a[2:5], [2, 3, 4]))
assert(ListEq(a[:3], [0, 1, 2]))
assert(ListEq(a[7:], [7, 8, 9]))
assert(ListEq(a[:], a))

# negative indexes
assert(ListEq(a[-3:], [7, 8, 9]))
assert(ListEq(a[:-7], [0, 1, 2]))
assert(ListEq(a[-4:-1], [6, 7, 8]))

# step
assert(ListEq(a[::2], [0, 2, 4, 6, 8]))
assert(ListEq(a[1::3], [1, 4, 7]))

# negative step
assert(ListEq(a[::-1], [9, 8, 7, 6, 5, 4, 3, 2, 1, 0]))
assert(ListEq(a[::-2], [9, 7, 5, 3, 1]))
assert(ListEq(a[5:1:-1], [5, 4, 3, 2]))
assert(ListEq(a[-1:-6:-2], [9, 7, 5]))

# out-of-range clamps silently (no error)
assert(ListEq(a[5:100], [5, 6, 7, 8, 9]))
assert(ListEq(a[-100:2], [0, 1]))
assert(a[100:].len == 0)
assert(ListEq(a[-100:], a))
assert(ListEq(a[-100:-98], []), "both bounds clamp to 0 -> empty")

# empty results
assert(a[4:4].len == 0)
assert(a[5:2].len == 0)
assert(a[2:8:-1].len == 0)

# step=0 -> ValueError with the SPEC message
ok = false
try {
    b = a[::0]
} catch e {
    ok = true
}
assert(ok, "slice step cannot be zero")

# slicing yields a new list object
c = a[:]
assert(ListEq(c, a) && id(c) != id(a))

<: "list-slice-battery OK"
