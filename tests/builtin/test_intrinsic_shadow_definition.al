#!al
# Guard: a user function or class defined with an intrinsic's name takes
# over reads and calls from the point of definition. The intrinsic-shadow
# sets only registered assignments and imports, so a defined
# function/class with a builtin name stayed dead code: the call and the
# bare read kept hitting the builtin descriptor.

function len(xs) {
  return 42
}
assert(len([1, 2, 3]) == 42, %"user len must win after definition, saw {len([1, 2, 3])}")

function sum(xs) {
  return 99
}
assert(sum([1, 2]) == 99, %"user sum must win after definition, saw {sum([1, 2])}")

class WeakSet {
  function tag() {
    return "user"
  }
}
w = WeakSet()
assert(w.tag() == "user", %"user class must win over the builtin name, saw {w.tag()}")

# A nested function with an intrinsic name shadows within its scope.
function outer() {
  function min(a, b) {
    return 77
  }
  return min(1, 2)
}
assert(outer() == 77, %"nested intrinsic-named function must resolve locally, saw {outer()}")

# A value-assignment shadow keeps working (already registered path): the
# bare read after the assignment binds the builtin's descriptor value
# instead of re-reading the builtin call form.
str2 = str
assert(type(str2).name == "intrinsic", %"assignment shadow still binds the builtin descriptor, saw {type(str2).name}")

print("intrinsic shadow definition guard complete")
