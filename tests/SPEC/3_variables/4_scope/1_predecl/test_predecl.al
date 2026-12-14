#!al
# Pre-declaration (bare name on its own line): both branches assign, reads
# after the statement are legal; existing bindings are untouched.
r
ok = true
if ok {
    r = "yes"
} else {
    r = "no"
}
assert(r == "yes", "read after every branch assigned")

# Declaring an existing binding keeps the value and the binding.
f = 5
f
assert(f == 5, "bare name over an existing local keeps the value")

# Re-declaration after the owning block exits.
if true {
    blk
    blk = "inner"
    assert(blk == "inner", "in-block read after in-block assignment")
}
blk = "outer"
assert(blk == "outer", "re-declaration recreates the binding")

# In-loop assignment then read inside the same iteration.
n
i = 0
while i < 3 {
    n = i
    assert(n == i, "in-iteration read after the in-iteration assignment")
    i = i + 1
}

<: "PASS predecl"
