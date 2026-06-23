# Test: co module.func(args) where module is an imported module.
# Without the InstCo argNames[0] == "this" fix, module functions
# called via co go through the SlotString method path and fail
# with "arguments size should not exceed parameters size" because
# module functions don't have 'this' in their parameter list.

import module_test_a

function TestCoAdd() {
    h = co module_test_a.add(3, 4)
    result = h.result
    assert(result == 7, "co add(3,4) should be 7, got " + str(result))
    <: "PASS: co module.func(args) works"
}

function TestCoMultiply() {
    h = co module_test_a.multiply(6, 7)
    result = h.result
    assert(result == 42, "co multiply(6,7) should be 42, got " + str(result))
    <: "PASS: co module.func(args) with more args works"
}

function TestCoNoArgs() {
    h = co module_test_a.description()
    result = h.result
    assert(result == "Module A with PI and basic math", "co description() should return string")
    <: "PASS: co module.func() with no args works"
}

TestCoAdd()
TestCoMultiply()
TestCoNoArgs()

<: "\nAll module coroutine tests passed"
