#!al
# Test void type comparison behavior

# void == void → true
x = void
assert(x == void)
assert(void == void)

# void != anything_else → true
assert(x != 0)
assert(x != 1)
assert(x != false)
assert(x != true)
assert(x != "")
assert(x != "hello")
assert(x != 0.0)
assert(x != 1.5)

# void == anything_else → false
assert(not (x == 0))
assert(not (x == false))
assert(not (x == 1))
assert(not (x == ""))

# void ordering → false
assert(not (x > 0))
assert(not (x < 0))
assert(not (x >= 0))
assert(not (x <= 0))

<: "void comparison tests passed!\n"