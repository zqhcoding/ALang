#!al
# Pin: function-parameter defaults must be compile-time constants - a call
# expression default is rejected at compile time (SPEC 6.2.1). The container
# extension accepts nested LITERALS only; a non-constant expression inside a
# container default is rejected the same way.

function G() {
    return 3
}
function F(x = G()) {
    return x
}
print("unreachable")
