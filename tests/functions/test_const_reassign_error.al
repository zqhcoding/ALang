#!al
# Negative pin: reassigning a const binding is a compile error.
function F() {
    const x = 5
    x = 6
    return x
}
F()
