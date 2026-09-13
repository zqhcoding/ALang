#!al
# Positive pins: shadowing rules under the function-scoped model.
# - a plain assignment inside a function shadows a module global (read of the
#   same name inside the function resolves to the local afterwards)
# - a for-in element reuses an existing local/param binding of the same name
#   (no per-loop scope) and keeps the last value
# - a for-in element may shadow an imported module namespace inside the body
#   (restore behavior is covered by test_for_elem_module_shadow.al)

gv = "global"
function ShadowRead() {
    gv = "local"
    return gv
}
assert(ShadowRead() == "local", "assignment inside function shadows the global for later reads")
assert(gv == "global", "the global itself is untouched by the shadowing write")

# for-elem reuses an existing binding
x = 100
for x : [1, 2] {
}
assert(x == 2, "for-elem reuses the existing binding and keeps the last value, got " + str(x))

# for-elem can clobber a parameter of the enclosing function
function P(p) {
    for p : [7] {
    }
    return p
}
assert(P(3) == 7, "for-elem reuses a parameter binding (function-scoped model)")

# nested same-name element loops share one binding (last writer wins)
depth = 0
for a : [1, 2] {
    for a : ["x", "y", "z"] {
        depth += 1
    }
    assert(a == "z", "inner loop element shadows outer within the inner body")
}
assert(a == "z", "shared binding keeps the last writer's value after both loops, got " + str(a))
assert(depth == 6, "inner loop ran 3 times per outer iteration")

<: "PASS: shadowing basics"
