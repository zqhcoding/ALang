#!al
# SPEC 15.1: type() built-in function
assert(type(42).name == "int")
assert(type("hello").name == "str")
assert(type(true).name == "bool")
assert(type([1, 2]).name == "list")
assert(type(3.14).name == "float")

# Type descriptor comparison via == and !=
assert(type(42) == type(99))
assert(type("hello") == type("world"))
assert(type(true) == type(false))
assert(type(42) != type("hello"))
assert(type(3.14) != type(42))
assert(type(true) != type(1))

<: "PASS: §15.1 type() function\n"
