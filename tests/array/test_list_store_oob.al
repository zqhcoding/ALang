#!al
# RED guard: list element-store out-of-bounds handling.
# The list reference defines negative indexing for access; the load path raises
# IndexError for out-of-range subscripts (both signs). The store path must
# agree with the load path: a negative out-of-range index must raise instead
# of silently clamping to slot 0, and a store must never introduce <invalid>
# elements into user data.

a = [1, 2, 3]

# Negative out-of-range store must raise, not clamp to index 0.
failed = false
try {
    a[-5] = 99
} catch e {
    failed = true
}
assert(failed, "a[-5] = 99 on len-3 list must raise IndexError")
assert(a[0] == 1, "element 0 must be untouched, got " + str(a[0]))
assert(a.len == 3)

# In-range negative store stays valid.
a[-1] = 33
assert(a[2] == 33)

# Auto-resize must not leak invalid slots into the list.
s = ["a"]
s[2] = "c"
assert(s.len == 3)
for x : s {
    assert(x != void, "gap fill must not be void/invalid")
}

<: "list-store-oob OK"
