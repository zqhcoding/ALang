#!al
# §18.6: built-in functions
assert(bool(0) == false)
assert(bool(1) == true)
assert(int(3.7) == 3)
assert(float(2) == 2.0)
assert(str(42) == "42")

assert(len("hello") == 5)
assert(chr(65) == "A")
assert(ord("A") == 65)
assert(abs(-5) == 5)
assert(min(3, 7) == 3)
assert(max(3, 7) == 7)
assert(range(3).len == 3)

assert(type(42).name == "int")

<: "PASS: §18.6 built-in functions\n"
