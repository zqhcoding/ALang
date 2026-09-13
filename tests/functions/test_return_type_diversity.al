#!al
# Positive pins: return type diversity (SPEC 5.4.8) -- one function may
# return different types across paths; the value's runtime type follows the
# returned expression.

function Pick(n) {
    if (n == 0) {
        return 42
    }
    if (n == 1) {
        return 2.5
    }
    if (n == 2) {
        return "str"
    }
    if (n == 3) {
        return true
    }
    if (n == 4) {
        return [1, 2]
    }
    if (n == 5) {
        return {"k": 1}
    }
    return void
}

assert(type(Pick(0)).name == "int", "int return type")
assert(type(Pick(1)).name == "float", "float return type")
assert(type(Pick(2)).name == "str", "str return type")
assert(type(Pick(3)).name == "bool", "bool return type")
assert(type(Pick(4)).name == "list", "list return type")
assert(type(Pick(5)).name == "dict", "dict return type")
assert(type(Pick(9)).name == "void", "explicit void return type")

assert(Pick(0) == 42 && Pick(2) == "str" && Pick(3) == true, "returned values compare correctly")

<: "PASS: return type diversity"
