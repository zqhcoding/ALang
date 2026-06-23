# Test: class attribute read inside if statement after same-name assignment
#
# Bug: `if boxHeight < 3` after `boxHeight = initBoxHeight` inside method
# causes "variable 'boxHeight' used before initialization" error.

class TestClass {
    boxHeight = 3

    method Read(initBoxHeight) {
        boxHeight = initBoxHeight
        if boxHeight < 3 {
            boxHeight = 3
        }
        return boxHeight
    }
}

tc = TestClass()
r = tc.Read(5)
assert(r == 5, "boxHeight should be 5")

r2 = tc.Read(1)
assert(r2 == 3, "boxHeight should be clamped to 3")

<: "PASS: class attr in if statement after assignment"
