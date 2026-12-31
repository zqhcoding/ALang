#!al
# Semantic lock for isinstance() across every argument shape the builtin
# accepts. SPEC builtin table: isinstance(x, t) answers whether x is an
# instance of t or of one of its subclasses. The guards pin:
#   - exact class and sibling rejection via the class object form;
#   - inherited matches through single and multiple inheritance chains
#     (including diamond shapes);
#   - builtin type descriptors (type(42) -> int) and intrinsic type names;
#   - non-instance arguments answering false, never throwing;
#   - exceptions against the exception hierarchy.
# The VM resolves these matches through class code indexes and type-name
# strings; every path below must keep answering identically as the
# resolution internals change.

failures = 0

function Check(name, cond) {
  extern failures
  if cond {
    return true
  }
  failures = failures + 1
  <: "FAIL: " + name + "\n"
  return false
}

class Animal {
  function Speak() {
    return "..."
  }
}

class Dog(Animal) {
  function Speak() {
    return "woof"
  }
}

class Puppy(Dog) {
}

class Robot {
}

# Diamond: two parents sharing a common ancestor.
class SwimAbility {
}
class FlyAbility {
}
class Duck(Animal, SwimAbility, FlyAbility) {
}

a = Animal()
d = Dog()
p = Puppy()
r = Robot()
duck = Duck()

# --- exact class matches (class object form) ---
Check("exact Animal", isinstance(a, Animal))
Check("exact Dog", isinstance(d, Dog))
Check("exact Puppy", isinstance(p, Puppy))
Check("exact Robot", isinstance(r, Robot))

# --- sibling rejection ---
Check("Dog is not Animal instance in reverse", !isinstance(a, Dog))
Check("Robot is not Animal", !isinstance(r, Animal))
Check("Dog is not Robot", !isinstance(d, Robot))
Check("Puppy is not sibling Dog-free", isinstance(p, Dog))

# --- inherited matches through the chain ---
Check("Dog instanceof Animal", isinstance(d, Animal))
Check("Puppy instanceof Dog", isinstance(p, Dog))
Check("Puppy instanceof Animal (grandparent)", isinstance(p, Animal))

# --- multiple inheritance including diamond ---
Check("Duck instanceof Animal", isinstance(duck, Animal))
Check("Duck instanceof SwimAbility", isinstance(duck, SwimAbility))
Check("Duck instanceof FlyAbility", isinstance(duck, FlyAbility))
Check("Dog instanceof SwimAbility is false", !isinstance(d, SwimAbility))

# --- builtin type descriptors (the type(...) form) ---
Check("int via type descriptor", isinstance(42, int))
Check("str via type descriptor", isinstance("x", str))
Check("float via type descriptor", isinstance(1.5, float))
Check("bool via type descriptor", isinstance(true, bool))
Check("list via type descriptor", isinstance([1, 2], list))
Check("dict via type descriptor", isinstance({"a": 1}, dict))
Check("set via type descriptor", isinstance({1}, set))
Check("int is not str", !isinstance(42, str))

# --- type descriptor of a class (type(instance) form) ---
Check("Dog via type(d) descriptor", isinstance(d, type(d)))
Check("Puppy via type(p) descriptor", isinstance(p, type(p)))
Check("Dog instance is not type(Puppy)", !isinstance(d, type(p)))

# --- intrinsic type-name form (int/str/... as bare intrinsic names) ---
Check("int via intrinsic name", isinstance(7, int))
Check("str via intrinsic name", isinstance("s", str))

# --- non-instance arguments answer false without throwing ---
Check("int is not Dog", !isinstance(42, Dog))
Check("str is not Animal", !isinstance("x", Animal))
Check("list is not Dog", !isinstance([], Dog))
Check("Dog class object is not an instance", !isinstance(Dog, Animal))

# --- exceptions against the exception hierarchy (type descriptor form) ---
err = RuntimeError("boom")
Check("RuntimeError via its own type descriptor", isinstance(err, type(err)))
Check("RuntimeError instanceof Exception via descriptor", isinstance(err, type(Exception("base"))))
Check("Exception is not a RuntimeError", !isinstance(Exception("base"), type(err)))

# --- wrong argument arity and bad second argument still raise ---
threw = false
try {
  isinstance(a)
} catch e : Exception {
  threw = true
}
Check("arity error raises", threw)

threw = false
try {
  isinstance(a, "Dog")
} catch e : Exception {
  threw = true
}
Check("string second argument raises", threw)

if failures != 0 {
  <: %"isinstance semantics: {failures} check(s) failed\n"
  assert(false)
}
<: "isinstance semantics: all checks passed\n"
