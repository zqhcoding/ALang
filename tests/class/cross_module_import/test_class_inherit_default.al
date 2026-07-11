import class_inherit_default_lib as lib

c1 = lib.Child()
assert(c1.greet() == "hi planet", "Child default param works")
assert(c1.greet("Alice") == "hi Alice", "Child with arg works")

c2 = lib.Child()
assert(c2.multiply(5) == 5, "multiply with default factor=1")
assert(c2.multiply(5, 3) == 15, "multiply with explicit factor=3")

b1 = lib.Base()
assert(b1.greet() == "hello world", "Base default param works")
assert(b1.greet("Earth") == "hello Earth", "Base with arg works")
assert(b1.add(7) == 7, "add with default y=0")
assert(b1.add(7, 3) == 10, "add with explicit y=3")

<: "All cross-module class instantiation with inheritance and defaults passed\n"
