x = "global"
function f() {
    x = "local"
    return x
}
assert(f() == "local")
assert(x == "global")
<: "PASS: §3.4 variable scoping rules\n"
