#!al
# A for-in element is a fresh binding scoped to the loop: it may shadow an
# outer name that was READ before the loop (the outer binding is never
# written; the loop element shadows it for the loop's duration).
function F() {
    x = "outer"
    xSeen = []
    for x : [1, 2] {
        xSeen.append(x)
    }
    assert(xSeen.len == 2 && xSeen[0] == 1 && xSeen[1] == 2, "element shadows the outer binding inside the loop")
    return x
}
assert(F() == "outer", "the outer binding keeps its value after the loop")
<: "element read-then-shadow allowed: PASS"
