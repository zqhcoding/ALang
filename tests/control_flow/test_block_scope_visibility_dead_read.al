#!al
# Block-scoped names die at block exit: a read after the block is a
# compile error (Model B block scoping).
if (true) {
    blkVar = 42
}
assert(blkVar == 42, "unreachable under block scoping")
