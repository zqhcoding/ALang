# Test void() builtin - SPEC 18.2, 18.6
# void() -> void: returns the void value (no-value marker)

# void() returns void
v = void()
assert(v == void)
assert(type(v).name == "void")

# void is falsy
assert(not void)
assert(void == false || void != true)

# void == void is true
assert(void == void)

# void != X (any non-void) is true
assert(void != 0)
assert(void != "")
assert(void != false)  # void is distinct from false
assert(void != 0.0)
assert(void != [])
assert(void != {})
assert(void != void == false)  # void == void is true, so != is false

# void != int 0 (even though 0 is falsy)
assert(void != 0)

# Ordering comparisons return false (per SPEC §18.2)
assert(void > 0 == false || (void > 0) == false)
assert(void < 0 == false || (void < 0) == false)

# not void is true
assert(not void == true)

# void in conditions (falsy)
if void {
    assert(false, "void should be falsy")
} else {
    assert(true)
}

# void assignment
x = void
assert(x == void)
assert(type(x).name == "void")

# void as function return value (implicit)
function ReturnsVoid() {
    return void
}
r = ReturnsVoid()
assert(r == void)

# void in list
arr = [void, 1, void]
assert(arr[0] == void)
assert(arr[1] == 1)
assert(arr[2] == void)
assert(arr.len == 3)

# void as dict value
d = {"key": void}
assert(d["key"] == void)

print("test_void: PASS")
