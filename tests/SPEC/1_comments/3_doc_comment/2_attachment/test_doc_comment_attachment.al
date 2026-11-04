#!al

# SPEC 1.3 attachment rule: a blank line between the comment run and the
# declaration detaches it (standalone comment run, no attachment). The
# language itself cannot observe attachment - that is tooling metadata -
# so this test pins the observable proxy: both shapes parse and run.

# Attached shape (no blank line before the declaration).
# Attached documentation
function attached() {
    return 1
}

# Detached shape (blank line severs attachment for tooling purposes).

# Detached comment run
function detached() {
    return 2
}

assert(attached() == 1, "attached declaration works")
assert(detached() == 2, "declaration after a blank-line-separated comment works")

<: "PASS: doc comment attachment shapes parse\n"
