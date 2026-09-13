#!al
# Pin: default values must be compile-time literals -- a function-call
# default is rejected at compile time (SPEC 6.2.1).

function G() {
    return 3
}
function F(x = G()) {
    return x
}
print("unreachable")
