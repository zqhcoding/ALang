#!al
# Positive tests: block scoping -- a name created inside an if/while/for
# body (or a bare block) is scoped to that block and goes out of scope at
# block exit; an assignment to a name that exists in an enclosing scope
# updates that binding (no implicit shadowing); the element of a for-in
# loop is always a fresh binding scoped to the loop.

# Assignment to an existing outer binding: blocks update the enclosing variable in place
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
assert(x == 42, "the assignment updates a pre-declared binding, got " + str(x))

# Assignment to an existing outer binding from a while body
i = 0
lastInner = void
while i < 3 {
    lastInner = "created-" + str(i)
    i += 1
}
assert(lastInner == "created-2", "pre-declared binding receives the last write, got " + str(lastInner))

# block-local names go out of scope at block exit (compile error, tested by
# test_block_scope_read_after_block.al in this directory)
