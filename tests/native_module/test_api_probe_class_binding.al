#!al
# Guard: native methods and constructors bound to an ALang class. The class
# is declared in ALang source and bound at module level of
# class_binding_helper. A call on an instance runs the native method with
# the instance as receiver, keyword arguments resolve through the names of
# the registration row, a subclass inherits the bindings, an ALang method of
# a subclass overrides a binding, and the constructor attaches native data
# to every instance of the class chain.

import api_probe_mod
import class_binding_helper
import class_binding_helper.Point

# Construction runs the bound constructor, which attaches the native payload.
point = Point(3, 4)
assert(type(point).name == "Point", %"the declared class names its instances, got: {type(point).name}")
assert(api_probe_mod.pointPayload(point) == 34, %"the constructor attached the native payload, got: {api_probe_mod.pointPayload(point)}")

# A native method runs with the instance as receiver.
assert(point.area() == 12, %"the bound method reads the instance, got: {point.area()}")
assert(point.describe() == "Point(3, 4)", %"the bound method renders the instance, got: {point.describe()}")

# Keyword arguments reach the bound method by its registered name.
assert(point.describe(y = 5) == "Point(3, 5)", %"a keyword argument fills the named parameter, got: {point.describe(y = 5)}")

# A subclass inherits the bindings; its construction runs the constructor of
# the base class once.
class ColoredPoint(Point) {
  color = "red"

  function paint() {
    return color
  }
}

colored = ColoredPoint(2, 5)
assert(type(colored).name == "ColoredPoint", %"the subclass names its instances, got: {type(colored).name}")
assert(colored.area() == 10, %"a subclass inherits the bound method, got: {colored.area()}")
assert(colored.paint() == "red", %"an ALang method of the subclass still runs, got: {colored.paint()}")
assert(api_probe_mod.pointPayload(colored) == 25, %"the base constructor ran for the subclass instance")

# An ALang method of a subclass overrides the binding.
class FlatPoint(Point) {
  function area() {
    return 0
  }
}

assert(FlatPoint(3, 4).area() == 0, "an ALang method of a subclass overrides a bound method")

# A constructor failure is raised at the construction site.
api_probe_mod.pointFailNextConstructor()
rejected = false
try {
  Point(1, 1)
} catch e {
  rejected = true
  assert(%"{e}".contains("rejected this point"), %"the constructor's error text, got: {e}")
}
assert(rejected, "a failing bound constructor fails the construction")

# The bindings are bound once: a second binding and a binding on a value that
# is not a class are rejected.
assert(api_probe_mod.bindPointMethods(Point) != 0, "a method cannot be bound twice")
assert(api_probe_mod.bindPointConstructor(Point) != 0, "a constructor cannot be bound twice")
assert(api_probe_mod.bindPointMethods(42) != 0, "a binding needs a class")

# A hot loop over the bound method keeps the contract under the JIT and the
# parallel scheduler: every call reads the same instance.
total = 0
for i : range(20000) {
  total += point.area()
}
assert(total == 240000, %"the bound method stays correct in a hot loop, got: {total}")

<: "PASS: native methods and constructors bind to an ALang class"
