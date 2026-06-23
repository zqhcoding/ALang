# Test: list.join() on class attr via cross-module access

class TestJoin {
    lines = []

    method Init() {
        this.lines = ["hello", "world"]
        return this.lines.join("\n")
    }

    method GetLines() {
        return this.lines
    }
}

_jt = TestJoin()

function TestJoinCross() {
    extern _jt
    _jt.Init()
    result = _jt.Init()
    <: "Cross-module join result type: " + type(result).name
    <: "Cross-module join result: " + str(result)
    assert(type(result).name == "str", "cross-module join should return string")
    assert(result == "hello\nworld", "cross-module join result mismatch")
    <: "PASS: cross-module list.join() on class attr"
}
