#!al
# Test native class mechanism

function TestExceptionCreate() {
    <: "TestExceptionCreate:\n"
    e = Exception("hello exception")
    assert(e != void)
    <: "  PASS\n"
}

function TestExceptionThrowCatch() {
    <: "TestExceptionThrowCatch:\n"
    try {
        throw Exception("custom error")
    } catch caught {
        assert(caught.message == "custom error")
        <: "  PASS\n"
    }
}

function TestExceptionTypeName() {
    <: "TestExceptionTypeName:\n"
    e = Exception("test")
    t = type(e)
    assert(t.name == "Exception")
    <: "  PASS\n"
}

function TestExceptionNoArg() {
    <: "TestExceptionNoArg:\n"
    e = Exception()
    assert(e.message == "exception")
    <: "  PASS\n"
}

function Main() {
    TestExceptionCreate()
    TestExceptionThrowCatch()
    TestExceptionTypeName()
    TestExceptionNoArg()
    <: "\n=== All Native Class Tests Passed ===\n"
}
Main()
