#!al

# SPEC 1.3: doc comments are ordinary comments to the interpreter - they carry
# no semantics, the declarations below them behave exactly the same.

# Compute the sum.
# Parameters:
#   a - left operand
#   b - right operand
# Returns: a + b
function add(a, b) {
    return a + b
}

# Maximum retry count
const kMaxRetry = 3

r = add(2, 3)
assert(r == 5, "documented function runs normally")
assert(kMaxRetry == 3, "documented const holds its value")

# A doc comment can also be re-opened like any comment: lines starting
# with # are ignored wholesale.
# x = this_is_not_code
y = 7
assert(y == 7, "commented-out line stays inert")

<: "PASS: doc comments are semantics-free\n"
