#!al
# §18.3: type() built-in function
assert(type(42).name == "int")
assert(type("hello").name == "str")
assert(type(true).name == "bool")
assert(type([1, 2]).name == "list")
assert(type(3.14).name == "float")

# TODO: type descriptor comparison via == not yet supported

<: "PASS: §18.3 type() function\n"
