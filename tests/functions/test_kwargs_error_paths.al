#!al
# Positive pins: keyword-argument error paths on user functions are catchable
# runtime TypeErrors (SPEC 6.3.5).

function Add(a, b) {
    return a + b
}

# unknown keyword name
caught = false
try {
    r = Add(a=1, x=2)
    print("unreachable")
} catch e {
    caught = true
    assert(type(e).name == "TypeError", "unknown kwarg must be TypeError, got " + type(e).name)
    assert(e.message == "function 'Add' has no parameter named 'x'", "unknown kwarg message, got: " + e.message)
}
assert(caught, "unknown kwarg on direct call must raise")

# unknown kwarg through a dynamic (variable) call -- same error channel
g = Add
caught2 = false
try {
    r2 = g(y=9)
    print("unreachable")
} catch e2 {
    caught2 = true
    assert(type(e2).name == "TypeError", "dynamic unknown kwarg must be TypeError")
}
assert(caught2, "unknown kwarg on dynamic call must raise")

# duplicate: parameter provided both positionally and by keyword
caught3 = false
try {
    r3 = Add(1, a=2)
    print("unreachable")
} catch e3 {
    caught3 = true
    assert(type(e3).name == "TypeError", "duplicate kwarg must be TypeError, got " + type(e3).name)
    assert(e3.message == "parameter 'a' already provided as positional argument",
           "duplicate message, got: " + e3.message)
}
assert(caught3, "positional+keyword collision must raise")

# missing required argument (no default) -- catchable, raised before body runs
function Need(a, b) {
    ran = globalRanFlag
    return a + b
}
globalRanFlag = 0
caught4 = false
try {
    r4 = Need(1)
    print("unreachable")
} catch e4 {
    caught4 = true
    assert(type(e4).name == "TypeError", "missing required arg must be TypeError, got " + type(e4).name)
    assert(e4.message == "missing required argument 'b' for Need.", "missing-arg message, got: " + e4.message)
}
assert(caught4, "missing required arg must raise")
assert(globalRanFlag == 0, "body must not execute when a required arg is missing")

# explicit void is the only way to observe omission inside the body
function MaybeDefault(x) {
    if (x == void) {
        return "omitted"
    }
    return "got:" + str(x)
}
assert(MaybeDefault(void) == "omitted", "explicit void reaches the body")
assert(MaybeDefault(5) == "got:5", "plain value reaches the body")

<: "PASS: kwargs error paths"
