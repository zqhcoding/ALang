#!al
# Comprehensive pins: control-flow bodies (if/else, while, for) do NOT
# introduce a scope -- body assignments bind in the enclosing function or
# module scope, stay readable after the statement, and share one slot across
# loop iterations. Bare {} blocks keep block scoping. The for-in element
# keeps its per-round fresh binding: closures created in the loop body
# capture the round's own element value. Every form below asserts the
# visible contract.

import logging

# ---- 1) conditional initialization without pre-declaration --------------
# if-branch taken
p1 = "file"
if p1 != "" {
    h1 = logging.FileHandler
} else {
    h1 = "stream"
}
assert(h1 == logging.FileHandler, "if-branch binding readable after the statement, got " + str(h1))

# else-branch taken
p2 = ""
if p2 != "" {
    h2 = "file"
} else {
    h2 = "stream"
}
assert(h2 == "stream", "else-branch binding readable after the statement, got " + str(h2))

# else-if chain: the executed link's binding survives
v = 2
if v == 1 {
    chain = "one"
} else if v == 2 {
    chain = "two"
} else {
    chain = "other"
}
assert(chain == "two", "else-if chain binding survives, got " + str(chain))

# an unexecuted branch leaves the binding unassigned: the read is rejected
# at COMPILE time (pinned by test_definite_assignment_maybe_uninit.al -- the
# branch binds the name but no path guarantees the assignment)

# ---- 2) while body -------------------------------------------------------
# (a first binding inside a body is readable only within that same body's
# statement flow; after the statement, only pre-declared bindings are
# guaranteed -- the missing-path case is a compile error)
i = 0
lastInner = void
while i < 3 {
    lastInner = "round-" + str(i)
    i += 1
}
assert(lastInner == "round-2", "pre-declared binding receives the last loop write, got " + str(lastInner))

# closures created in a while body share the live slot: every closure sees
# the final value
wclosures = []
j = 0
while j < 3 {
    wval = j * 10
    wclosures.append(function() {
        return wval
    })
    j += 1
}
assert(wclosures[0]() == 20 && wclosures[1]() == 20 && wclosures[2]() == 20,
       "while-body closures see the live (final) value")

# ---- 3) for-in body -------------------------------------------------------
acc = 0
for k : [1, 2, 3] {
    acc = acc + k
}
assert(acc == 6, "pre-declared binding accumulates the loop writes, got " + str(acc))

fclosures = []
for f : ["a", "b"] {
    fclosures.append(function() {
        return f
    })
}
assert(fclosures[0]() == "b" && fclosures[1]() == "b", "for-body closures see the live (final) value")

# ---- 4) nested control flow ----------------------------------------------
# a pre-declared binding assigns through every layer of nesting; a FIRST
# binding in a nested body stays maybe-unassigned for later reads
total = 0
oddOnly = void
for n : [1, 2] {
    if n % 2 == 1 {
        oddOnly = n
        while oddOnly < 10 {
            oddOnly += 5
        }
    }
    total += n
}
assert(oddOnly == 11, "nested-body writes reach the pre-declared binding, got " + str(oddOnly))
assert(total == 3, "outer loop ran fully")

# ---- 5) try/catch body ----------------------------------------------------
try {
    tcInner = "from-try"
    throw ValueError("boom")
} catch e {
    tcInner = tcInner + "+catch"
}
assert(tcInner == "from-try+catch", "try/catch body bindings survive, got " + str(tcInner))

# ---- 6) function scope: the same rules inside a function ------------------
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

# a body-created binding inside a FUNCTION shadows a same-name module global
# (the long-standing function-scope rule): the function reads its own local,
# the module binding is untouched (cross-function writes need extern, 6.7)
gv = "module"
function AssignThrough() {
    if true {
        gv = "assigned-in-body"
    }
    return gv
}
assert(AssignThrough() == "assigned-in-body", "the body assignment creates a function-local shadow")
assert(gv == "module", "the module binding is untouched without extern")

# ---- 7) other binding forms inside bodies ---------------------------------
# augmented assignment creates the binding
if true {
    augNew = 10
    augNew += 5
}
assert(augNew == 15, "augmented assignment creates a body binding, got " + str(augNew))

# multiple assignment creates bindings
if true {
    ma, mb = [1, 2]
}
assert(ma == 1 && mb == 2, "multiple assignment in a body creates bindings")

# annotated declaration creates a typed binding
if true {
    ann : int = 7
    ann += 1
}
assert(ann == 8, "annotated declaration in a body creates a binding")

# const in a body: a new read-only binding at the enclosing scope
if true {
    const cval = 99
}
assert(cval == 99, "const in a body creates the binding")
# the write-rejection half is a compile error, pinned by the SPEC 3.5 suite

# ---- 8) bare {} block keeps block scoping ---------------------------------
# assign-through works; the death half (a bare-block-created name is a
# compile error after the block) is pinned by
# test_block_scope_visibility_dead_read.al
bareOuter = 1
{
    bareOuter = 41
}
assert(bareOuter == 41, "bare block assigns through to the outer binding")

# ---- 9) for-in element contract is unchanged ------------------------------
# function level: per-round fresh binding, per-round closure capture, death
# at exit
function ElementCapture() {
    ecs = []
    for e : [1, 2, 3] {
        ecs.append(function() {
            return e
        })
    }
    return ecs
}
ecs = ElementCapture()
assert(ecs[0]() == 1 && ecs[1]() == 2 && ecs[2]() == 3, "element keeps per-round closure capture")

# module level: closures read the live global view
mclosures = []
for me : [1, 2, 3] {
    mclosures.append(function() {
        return me
    })
}
assert(mclosures[0]() == 3 && mclosures[2]() == 3, "module-level closures read the live global view")

# module level: the element binding persists (the module-level binding rule)
for me2 : [7, 8, 9] {
}
assert(me2 == 9, "module-level element persists with the last iterated value")

# function level: the element shadows an existing local and restores it
function ElementShadowRestore() {
    existing = "before"
    for existing : [7, 8] {
        assert(existing >= 7, "element drives the loop")
    }
    return existing
}
assert(ElementShadowRestore() == "before", "the function-level outer binding keeps its value")

<: "PASS: control-flow body scoping comprehensive"
