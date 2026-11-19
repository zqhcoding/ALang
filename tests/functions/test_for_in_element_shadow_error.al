#!al
# Negative pin: a for-in element binding that creates a
# local for an outer name already read in this scope is a compile error.
x = 0
function F() {
    v = x
    for x : [1, 2] {}
    return v
}
F()
