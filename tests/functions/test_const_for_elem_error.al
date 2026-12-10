#!al
# A for-in element never writes an existing binding: under block scoping the
# element is a fresh binding scoped to the loop, so a const binding with the
# same name is shadowed (never written) and stays intact afterwards.
function F() {
    const i = 0
    for i : [1, 2] {
        assert(i >= 1, "element shadows the const inside the loop")
    }
    return i
}
assert(F() == 0, "the const binding keeps its value after the loop")
<: "const shadowed by element: PASS"
