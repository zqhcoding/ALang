#!al
# Positive pins: block scoping (Model B) -- a name created inside an
# if/while/for body (or a bare block) is scoped to that block and dies at
# block exit; assignment to a name that exists in an enclosing scope
# assigns through to it (no implicit shadowing); the element of a for-in
# loop is always a fresh binding scoped to the loop.

# assign-through: blocks mutate the enclosing variable in place
outerAcc = 1
{
    outerAcc += 10
    {
        outerAcc += 100
    }
}
assert(outerAcc == 111, "blocks mutate the enclosing variable in place, got " + str(outerAcc))

# conditional initialization: pre-declare, then assign through the branches
x = void
if true {
    x = 42
}
assert(x == 42, "assign-through reaches a pre-declared binding, got " + str(x))

# assign-through a while body
i = 0
lastInner = void
while i < 3 {
    lastInner = "created-" + str(i)
    i += 1
}
assert(lastInner == "created-2", "pre-declared binding receives the last write, got " + str(lastInner))

# block-local names die at block exit (compile error, pinned by the
# .expected file in this directory)
