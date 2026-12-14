#!al
# Positive tests: control-flow body scoping. Control-flow statement bodies
# (if/else, while, for) do NOT introduce a scope: body assignments bind in
# the enclosing function/module scope, so conditional initialization needs
# no pre-declaration and names created in a loop body stay readable after
# the loop. Bare {} blocks still introduce a scope (the dead-read test for
# that lives in test_block_scope_visibility_dead_read). The element of a
# for-in loop is always a fresh per-round binding scoped to the loop (pinned
# by the for-in suite).

# assign-through: bodies mutate the enclosing variable in place
outerAcc = 1
if true {
    outerAcc += 10
}
{
    outerAcc += 100
}
while outerAcc < 200 {
    outerAcc += 1
}
assert(outerAcc == 200, "bodies and bare blocks mutate the enclosing variable, got " + str(outerAcc))

# conditional initialization WITHOUT pre-declaration (Python idiom)
path = "file"
if path != "" {
    h = "file-handler"
} else {
    h = "stream-handler"
}
assert(h == "file-handler", "branch-created binding is readable after the if/else, got " + str(h))

# a loop body assigns through to a pre-declared binding, which stays
# readable after the loop (a FIRST binding inside the body stays
# maybe-unassigned: reading it after the loop is a compile error, covered by
# the dead-read file)
i = 0
lastInner = void
while i < 3 {
    lastInner = "created-" + str(i)
    i += 1
}
assert(lastInner == "created-2", "pre-declared binding receives the last loop write, got " + str(lastInner))

# the same for a for-in body: pre-declared binding receives the writes
acc = 0
lastK = void
for k : [1, 2, 3] {
    acc = acc + k
    lastK = k
}
assert(acc == 6 && lastK == 3, "pre-declared binding receives the loop writes, got acc=" + str(acc) + " lastK=" + str(lastK))

# closures created in a control-flow body share the live slot: every
# closure observes the final value
closures = []
j = 0
while j < 3 {
    val = j * 10
    closures.append(function() {
        return val
    })
    j += 1
}
assert(closures[0]() == 20 && closures[2]() == 20, "body closure sees the live (final) value")

# function scope: the same rules inside a function
function BodySemantics() {
    if true {
        inner = "from-branch"
    }
    while true {
        inner = inner + "+while"
        break
    }
    return inner
}
assert(BodySemantics() == "from-branch+while", "function-body bindings survive control flow")

# bare {} block: a block-scoped binding dies at exit (compile error covered
# separately); an OUTER binding assigns through
bareAcc = 1
{
    bareAcc = 41
    innerBare = 7
}
assert(bareAcc == 41, "bare block assigns through to the outer binding")

<: "PASS: control-flow body scoping"
