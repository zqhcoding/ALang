#!al
# Pin: default values must be compile-time literals -- a function-call
# default is rejected at compile time.

function G() {
    return 3
}
function F(x = G()) {
    return x
}
print("unreachable")
