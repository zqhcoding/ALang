#!al
# Test: extern write semantics (spec 6.7) -- an assignment to an outer-scope
# name without `extern` creates a new local; reads auto-resolve through the
# scope chain; `extern` routes the store to the nearest enclosing scope
# (upvalue for parent locals, StoreGlobal for module globals).
#
# Regression: the compiler used to emit StoreGlobal when the same name had
# been READ as a global earlier in the function (a "read global, write
# local" order heuristic), so a module-global update worked or silently
# shadowed depending on statement order. Writes must follow one rule.

# --- module globals used by the cases below
gWriteFirst = 0
gReadFirst = 0
gExtern = 0
gAug = 0
gAugExtern = 0
gRead = 7

# Case 1: parent-local capture -- write without extern shadows
function MakeShadow() {
    c = 0
    function Inc() {
        c = c + 1
        return c
    }
    function Get() {
        return c
    }
    return [Inc, Get]
}
pairShadow = MakeShadow()
incShadow = pairShadow[0]
getShadow = pairShadow[1]
assert(incShadow() == 1, "case1: read inside the closure sees the outer value")
assert(getShadow() == 0, "case1: write without extern must not reach the parent local")

# Case 2: parent-local capture with extern accumulates
function MakeExtern() {
    c = 0
    function Inc() {
        extern c
        c = c + 1
        return c
    }
    return Inc
}
incExtern = MakeExtern()
assert(incExtern() == 1, "case2: first increment")
assert(incExtern() == 2, "case2: extern write reaches the parent local")
assert(incExtern() == 3, "case2: state persists across calls")

# Case 3: module global, write-first -- local shadow, global untouched
function BumpWriteFirst() {
    gWriteFirst = 5
    return gWriteFirst
}
assert(BumpWriteFirst() == 5, "case3: the function reads back its own local")
assert(gWriteFirst == 0, "case3: write-first assignment without extern must not update the global")

# Case 4: module global, read-first -- the order the old heuristic keyed on
function BumpReadFirst() {
    v = gReadFirst
    gReadFirst = v + 1
    return gReadFirst
}
assert(BumpReadFirst() == 1, "case4: the read resolves to the global")
assert(gReadFirst == 0, "case4: read-first order must not update the global either")

# Case 5: module global with extern updates
function BumpExtern() {
    extern gExtern
    gExtern = gExtern + 1
    return gExtern
}
BumpExtern()
BumpExtern()
assert(gExtern == 2, "case5: extern writes update the module global")

# Case 6: augmented assignment follows the same rule as plain assignment
function AugNoExtern() {
    gAug += 1
    return gAug
}
assert(AugNoExtern() == 1, "case6: the aug read resolves to the global")
assert(gAug == 0, "case6: augmented assignment without extern must not update the global")

function AugExtern() {
    extern gAugExtern
    gAugExtern += 1
    return gAugExtern
}
AugExtern()
AugExtern()
assert(gAugExtern == 2, "case6: extern augmented assignment updates the global")

# Case 7: plain reads never need extern
function ReadGlobal() {
    return gRead
}
assert(ReadGlobal() == 7, "case7: reads auto-resolve module globals")

<: "PASS: extern write semantics"
