#!al
# Negative pin (spec 3.4.1): reassigning a const binding is a compile error.
function F() {
    const x = 5
    x = 6
    return x
}
F()
