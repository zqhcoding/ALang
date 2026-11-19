#!al
# Guard: `function` must be accepted as a catch type filter and must match a
# thrown function value (the catch filter lists `function` among the legal value
# type names for `catch e : Type`).
#
# Current behavior: the parser rejects the construct at compile time with
# "expected type name after : in catch", so this file does not compile.
#
# Expected after fix: the file compiles and both asserts pass.

fn1 = function() {
  return 1
}

r1 = ""
try {
  throw fn1
} catch e : function {
  r1 = "function-filter"
} catch e {
  r1 = %"missed:{type(e).name}"
}
assert(r1 == "function-filter", %"catch e : function must match a thrown function, got {r1}")

assert(fn1() == 1, "the thrown function value must stay callable after the catch")

<: "PASS: catch function filter"
