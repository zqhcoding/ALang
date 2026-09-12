#!al
# SPEC §18.6: any(x) / all(x) — truthiness aggregation
# - list: any() true iff any element truthy (empty list -> false)
# - list: all() true iff all elements truthy (empty list -> true)
# - non-list value: both return the value's truthiness
# - arity: exactly 1 argument, else TypeError

# list semantics
assert(any([false, false, true]) == true)
assert(any([false, false]) == false)
assert(all([true, 1, "x"]) == true)
assert(all([true, false]) == false)

# empty-list values
assert(any([]) == false)
assert(all([]) == true)

# truthy elements of various types
assert(any([0, 0.0, "", void, 2]) == true)
assert(all([1, "x", [0], 0.5]) == true)
# falsy elements: int 0, float 0.0, "", void (container elements count as truthy)
assert(any([0, 0.0, "", void]) == false)
assert(all([1, "", 2]) == false)

# non-list argument falls back to the value's truthiness
assert(any(1) == true)
assert(any("") == false)
assert(all([1]) == true)

# result is a real bool
assert(type(any([1])) == type(true))
assert(type(all([1])) == type(true))

# arity: zero or multiple arguments throw TypeError
try {
    any()
    assert(false, "any() with no args should throw")
} catch e {
    assert(type(e).name == "TypeError", "any() arity error should be TypeError, got: " + type(e).name)
}

try {
    all([1], [2])
    assert(false, "all() with 2 args should throw")
} catch e {
    assert(type(e).name == "TypeError", "all() arity error should be TypeError, got: " + type(e).name)
}

<: "any/all spec OK"
