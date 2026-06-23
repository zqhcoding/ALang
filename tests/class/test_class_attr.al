# Test: list.join() on class attribute list — does it return correct string?

class TestJoin {
    lines = []

    method Init() {
        this.lines = ["hello", "world"]
        return this.lines.join("\n")
    }
}

tj = TestJoin()
r = tj.Init()
<: "join result type: " + type(r).name
<: "join result: " + str(r)
assert(type(r).name == "str", "join should return string, got " + type(r).name)
assert(r == "hello\nworld", "join result should be hello\\nworld, got " + str(r))
<: "PASS: list.join() on class attr works"
