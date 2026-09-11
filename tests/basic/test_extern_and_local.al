# Test: does module-level variable reassignment with `extern` declaring
_x = 0

function SetLocalX(n) {
    _x = n   # <-- Just create a local _x, not set global _x
}

function SetX(n) {
    extern _x   # <-- Use global _x
    _x = n
}

function GetX() {
    return _x
}

SetLocalX(42)
result = GetX()
<: "GetX() = " + str(result) + "\n"
if result == 0 {
    <: "PASS: reassignment visible\n"
} else {
    <: "FAIL: reassignment NOT visible (result=" + result + ")\n"
    assert(false, 'reassignment NOT visible')
}

SetX(42)
result = GetX()
<: "GetX() = " + str(result) + "\n"
if result == 42 {
    <: "PASS: reassignment visible\n"
} else {
    <: "FAIL: reassignment NOT visible (result=" + result + ")\n"
    assert(false, 'reassignment NOT visible')
}
