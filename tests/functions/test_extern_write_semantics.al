#!al
# Test: extern write semantics -- a write-first assignment to an
# outer-scope name without `extern` creates a new local; reads auto-resolve
# through the scope chain; a read-then-bare-assign of an outer name is a
# compile error (pinned separately in tests/SPEC); `extern` routes the store
# to the nearest enclosing scope (upvalue for parent locals, StoreGlobal for
# module globals).

# --- module globals used by the cases below
gWriteFirst = 0
gExtern = 0
gAugExtern = 0
gRead = 7

# Case 1: parent-local capture -- write-first assignment without extern
# shadows (the closure sees its own local, the parent stays untouched)
function MakeShadow() {
    c = 0
    function Inc() {
        c = 42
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
assert(incShadow() == 42, "case1: write-first assignment shadows with a fresh local")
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

# Case 4 (moved): read-first module-global updates are a compile error under the extern rules -- pinned by
# the extern rules -- pinned by tests/SPEC/6_functions/7_extern/1_scope/
# test_shadow_read_then_assign_global.al

# Case 5: module global with extern updates
function BumpExtern() {
    extern gExtern
    gExtern = gExtern + 1
    return gExtern
}
BumpExtern()
BumpExtern()
assert(gExtern == 2, "case5: extern writes update the module global")

# Case 6 (moved): augmented assignment to an outer name without extern is a
# compile error under the extern rules -- pinned by
# tests/SPEC/6_functions/7_extern/1_scope/test_shadow_augassign_global.al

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
