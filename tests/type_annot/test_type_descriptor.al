#!al
# type() descriptor (SPEC §18.3) — every runtime type
# name, container discrimination, equality comparison, and the .name attr.

assert(type(1).name == "int")
assert(type(1.5).name == "float")
assert(type(true).name == "bool")
assert(type("s").name == "str")
assert(type(b"x").name == "bytes")
assert(type([]).name == "list")
assert(type(set()).name == "set")
assert(type({}).name == "dict")
assert(type(void).name == "void")

# container discrimination: list/set/dict are distinct descriptors
assert(type([1]) != type({1}))
assert(type({}) != type([]))
assert(type({"a": 1}) == type({}))

# class instances report their class name (SPEC 18.3, 27.1)
class Circle {
  r = 1
}
c = Circle()
assert(type(c).name == "Circle")  # instances report their class name (SPEC 18.3, 27.1)

# equality-based type check usage
x = 42
assert(type(x) == type(43))
assert(!(type(x) == type("s")))

<: "type descriptor PASS"
