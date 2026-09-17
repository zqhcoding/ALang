#!al
# Negative pin (spec 3.4.1 + 5.2.2): a for-in element reusing a const local
# slot is a compile error (the loop stores into it every iteration).
function F() {
    const i = 0
    for i : [1, 2] {}
    return i
}
F()
