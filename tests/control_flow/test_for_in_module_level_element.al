#!al
# A3/A5: module-level for-in elements. The element is a fresh binding per
# iteration, nested same-name loops keep independent bindings, and closures
# created in a module-level loop capture the per-iteration binding.

# A3: the inner same-name element must not overwrite the outer element; the
# outer element keeps its own value after the inner loop.
out = []
for x : [1, 2] {
    for x : [10, 20] { }
    out.append(x)
}
assert(out.len == 2 && out[0] == 1 && out[1] == 2,
       "the outer element keeps its own value, got " + str(out))

# A5: module-level closures capture per-iteration bindings (not one shared
# binding): each closure returns its own iteration's value.
fns = []
for i : [1, 2, 3] {
    fns.append(function() { return i })
}
assert(fns[0]() == 1, "module-level closure captures iteration 1")
assert(fns[1]() == 2, "module-level closure captures iteration 2")
assert(fns[2]() == 3, "module-level closure captures iteration 3")

# The module-level element dies at loop exit; a same-name module binding
# keeps its pre-loop value.
pre = "before"
for pre : [7, 8, 9] { }
assert(pre == "before", "the module-level outer binding keeps its value")

<: "PASS for-in module level element"
