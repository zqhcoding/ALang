x = "global"
function F() {
    x = "local"
    return x
}
assert(F() == "local")
assert(x == "global")
<: "PASS: §3.4 variable scoping rules\n"
