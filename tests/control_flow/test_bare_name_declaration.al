#!al
# Bare-name declaration (4.8): a lone identifier on its own line declares the
# binding. Covers the four write shapes, the no-op forms on existing
# bindings (locals, builtins, import names, const names), re-declaration
# after the owning block exits, and the in-loop assignment followed by a
# read inside the same iteration.

# ---- 1. The four example write shapes --------------------------------------
# (a) conditional initialization: declare, assign in both branches, read.
a
c1 = true
if c1 {
    a = 1
} else {
    a = 2
}
assert(a == 1, "branch assignment lifts the flag")

# (b) straight assignment right after the declaration.
b
b = 10
assert(b == 10, "assign right after declaration")

# (c) void-check idiom: the value may be void, so initialize with void.
d
d = void
assert(d == void, "void initialization")

# (d) nested control flow: both leaves of the inner if assign, the outer
# branches assign too, so the read after the statement is legal.
e
c2 = 1
if c2 == 1 {
    if c2 == 2 {
        e = "x"
    } else {
        e = "y"
    }
} else {
    e = "z"
}
assert(e == "y", "nested branches all assign")

# ---- 2. Declaring an existing binding is a no-op ---------------------------
# A local already bound: the bare statement must not clear it.
f = 5
f
assert(f == 5, "bare name over an existing local keeps the value")

# A builtin function name: the declaration must not shadow it.
len
assert(len([1, 2, 3]) == 3, "bare name over a builtin keeps it callable")

# An imported module name stays usable.
import re
re
rx = re.compile("\\d+")
assert(rx.match("42") != void, "bare name over an import keeps the module")

# A const name stays bound and the bare statement cannot reset it.
const G = 7
G
assert(G == 7, "bare name over a const keeps it")

# ---- 3. Re-declaration after the owning block exits ------------------------
if true {
    blk
    blk = "inner"
    assert(blk == "inner", "read after in-block assignment")
}
blk = "outer"
assert(blk == "outer", "re-declaration recreates the binding")

# ---- 4. In-loop assignment then read inside the same iteration -------------
n
i = 0
while i < 3 {
    n = i
    assert(n == i, "read after the in-loop assignment")
    i = i + 1
}

<: "PASS bare name declaration"
