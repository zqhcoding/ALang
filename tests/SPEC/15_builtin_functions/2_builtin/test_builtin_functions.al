#!al
# SPEC 15.2: built-in functions
assert(!bool(0))
assert(bool(1))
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
assert(type("hi").name == "str")
assert(type([1,2]).name == "list")
assert(type({1:2}).name == "dict")
assert(type({1,2}).name == "set")

# void() constructor
v = void()
assert(type(v).name == "void")
assert(v == void)

# fstr() concatenates arguments (does NOT interpolate {...}; use %"..." for that)
name = "world"
assert(fstr("hello ", name) == "hello world")
assert(fstr("a", 1, true) == "a1true")

# assert with message (no-op when true)
assert(1 == 1, "should not fire")

# waitGroup() creates a WaitGroup (type name per SPEC 14.13 naming contract)
wg = waitGroup()
assert(type(wg).name == "waitGroup")

# built-in methods follow camelCase (str.rfind is the all-lowercase exception)
s = "hello"
assert(s.startsWith("he") == true)
assert(s.rfind("l") == 3)
# .toString() works on containers (not on strings themselves)
arr = [1, 2, 3]
assert(arr.toString() == "[1, 2, 3]")
sl = {1, 2}
assert(sl.toList().len == 2)

<: "PASS: §15.2 built-in functions\n"
