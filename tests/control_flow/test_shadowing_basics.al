#!al
# Positive pins: shadowing rules under the block-scoped model (Model B).
# - a plain assignment inside a function shadows a module global (read of the
#   same name inside the function resolves to the local afterwards)
# - a for-in element is always a fresh binding scoped to the loop: it shadows
#   an existing local/param for the loop's duration and dies at loop exit
#   (the outer binding keeps its value; post-loop reads of the element name
#   are a compile error, pinned by test_for_in_element_shadow_error.al)
# - at module level the element binding IS the module binding: it persists
#   after the loop (the module-level binding rule)
# - a for-in element may shadow an imported module namespace inside the body
#   (restore behavior is covered by test_for_elem_module_shadow.al)

gv = "global"
function ShadowRead() {
    gv = "local"
    return gv
}
assert(ShadowRead() == "local", "assignment inside function shadows the global for later reads")
assert(gv == "global", "the global itself is untouched by the shadowing write")

# for-elem shadows the existing binding for the loop and leaves it untouched
# (function scope). At MODULE level the element IS the module binding (the
# module-level binding rule): the loop leaves the last iterated value.
x = 100
function ShadowByLoop() {
    for x : [1, 2] {
        assert(x < 3, "element shadows the outer binding inside the loop")
    }
    return x
}
assert(ShadowByLoop() == 100, "the function-level outer binding keeps its value, got " + str(x))
for x : [1, 2] {
    assert(x < 3, "module-level element drives the loop")
}
assert(x == 2, "module-level element keeps the last iterated value, got " + str(x))

# for-elem shadows a parameter of the enclosing function
function P(p) {
    for p : [7] {
        assert(p == 7, "element shadows the parameter inside the loop")
    }
    return p
}
assert(P(3) == 3, "the parameter itself is untouched by the loop element")

# nested same-name element loops: each loop owns a fresh binding; after the
# inner loop the outer element binding is restored (round value intact)
depth = 0
for a : [1, 2] {
    for a : ["x", "y", "z"] {
        depth += 1
    }
    assert(depth == 3 || depth == 6, "inner loop ran 3 times per outer iteration")
}
assert(depth == 6, "inner loop ran 3 times per outer iteration")

<: "PASS: shadowing basics"
