# Model B block scoping: a block-scoped name read after its block is a
# compile error.
if true {
    block_var = 1
}
assert(block_var == 1, "unreachable")
