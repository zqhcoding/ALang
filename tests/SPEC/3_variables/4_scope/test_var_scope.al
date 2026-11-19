x = "global"
function F() {
    x = "local"
    return x
}
assert(F() == "local")
assert(x == "global")
<: "PASS: variable scoping rules\n"
