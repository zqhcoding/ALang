#!al
# Negative pin: a for-in element reusing a const local
# slot is a compile error (the loop stores into it every iteration).
function F() {
    const i = 0
    for i : [1, 2] {}
    return i
}
F()
