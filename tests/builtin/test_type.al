# Test type() builtin - SPEC 18.3, 18.6
# type(x) -> TypeDesc: returns type descriptor; .name returns type name string

# Type of int
t1 = type(42)
assert(t1 != void)
assert(type(t1).name == "type" || type(t1).name == "object")
assert(t1.name == "int")

# Type of float
assert(type(3.14).name == "float")

# Type of bool
assert(type(true).name == "bool")
assert(type(false).name == "bool")

# Type of string
assert(type("hello").name == "str")

# Type of void
assert(type(void).name == "void")

# Type of list
assert(type([1, 2, 3]).name == "list")
assert(type([]).name == "list")

# Type of dict
assert(type({"k": "v"}).name == "dict")
assert(type({}).name == "dict")

# Type of set
assert(type(set(1, 2, 3)).name == "set")
assert(type(set()).name == "set")

# Type of bytes
assert(type(b"hello").name == "bytes")

# Type of function
function F() { return 0 }
assert(type(F).name == "function")

# Type equality: type(x) == type(y) for same type
assert(type(1) == type(2))
assert(type(1.0) == type(2.5))
assert(type("a") == type("b"))
assert(type([]) == type([1]))

# Type inequality: different types
assert(type(1) != type(1.0))
assert(type(1) != type("1"))
assert(type(true) != type(1))
assert(type([]) != type({}))

# Type of class instance
class Point {
    x = 10
    y = 20
}
p = Point()
assert(type(p).name == "object" || type(p).name == "class" || type(p).name == "Point")

# .name is a string
n = type(42).name
assert(type(n).name == "str")
assert(n == "int")

print("test_type: PASS")
