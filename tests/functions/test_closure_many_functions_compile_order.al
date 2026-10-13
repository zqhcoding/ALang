# Test: compile-order guard for many top-level functions whose closure
# arguments capture and subscript-assign parent-scope lists (the ut_menubar
# shape, issue tofix_181): 17 functions in order-sensitive composition, each
# registering a closure into a shared dispatcher, then running all of them.
# Guards the codeStack_/codes_ emplace ordering (the function's Code must be
# emplaced before the forward-local pre-scan reads CurrentCode()) and the
# runtime slot integrity (every closure's counter must have advanced exactly
# once - a void/stale upvalue or a stranded closure fails the count).

dispatch = []
counters = {"a": 0, "b": 0, "c": 0, "d": 0, "e": 0, "f": 0, "g": 0, "h": 0,
            "i": 0, "j": 0, "k": 0, "l": 0, "m": 0, "n": 0, "o": 0, "p": 0, "q": 0}

function AddCase(key) {
    dispatch.append(function() {
        counters[key] = counters[key] + 1
    })
}

# 17 registration functions in mixed order (matches the downstream shape:
# the closure bodies subscript-read/assign the captured parent state).
function T01() { AddCase("a") }
function T02() { AddCase("b") }
function T03() { AddCase("c") }
function T04() { AddCase("d") }
function T05() { AddCase("e") }
function T06() { AddCase("f") }
function T07() { AddCase("g") }
function T08() { AddCase("h") }
function T09() { AddCase("i") }
function T10() { AddCase("j") }
function T11() { AddCase("k") }
function T12() { AddCase("l") }
function T13() { AddCase("m") }
function T14() { AddCase("n") }
function T15() { AddCase("o") }
function T16() { AddCase("p") }
function T17() { AddCase("q") }

T17()
T03()
T01()
T16()
T08()
T02()
T11()
T05()
T13()
T09()
T15()
T04()
T10()
T06()
T14()
T07()
T12()

i = 0
while i < dispatch.len {
    dispatch[i]()
    i += 1
}

keys = ["a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q"]
total = 0
for k : keys {
    assert(counters[k] == 1, "closure for " + k + " ran " + str(counters[k]) + " times (want 1)")
    total += counters[k]
}
assert(total == 17, "total closures run: " + str(total) + " (want 17)")

<: "PASS test_closure_many_functions_compile_order\n"
