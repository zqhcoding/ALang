#!al
# Bare {} blocks still introduce a scope: a name created inside a bare block
# dies at block exit, so a read after the block is a compile error. Bare
# blocks are the only statement-level scoping construct besides the for-in
# element; control-flow bodies (if/while/for) bind through to the enclosing
# scope and never kill names.

x = void
{
    x = 5
    blockOnly = 42
}
assert(x == 5, "assign-through from a bare block works")

function DeadRead() {
    {
        scoped = 1
    }
    return scoped
}

<: "unreachable"
