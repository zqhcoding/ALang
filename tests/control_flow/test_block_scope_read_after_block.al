#!al
# A name created inside a block goes out of scope at block exit: reading it
# after the block is a compile error.
if (true) {
    blkVar = 42
}
assert(blkVar == 42, "unreachable under block scoping")
