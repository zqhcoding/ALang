# SPEC §18.6: builtin new interfaces - isinstance, hasattr, getattr, setattr, repr, etc.
# TODO: impl pending - all tests RED until new interfaces are implemented
import sys

# Test 1: isinstance
assert(isinstance(42, int) == true)  # int is a type
assert(isinstance("hello", str) == true)
assert(isinstance(42, str) == false)

# Test 2: hasattr / getattr / setattr on objects
class Point {
  x = 0
  y = 0
}
p = Point()
assert(hasattr(p, "x") == true)
assert(hasattr(p, "z") == false)
assert(getattr(p, "x") == 0)
assert(getattr(p, "z", "default") == "default")  # with default
setattr(p, "x", 42)
assert(p.x == 42)

# Test 2b: AttributeError is catchable by : AttributeError and : Exception (MRO)
attrErrCaught = false
try {
  v = getattr(p, "nonexistent")
} catch e : AttributeError {
  attrErrCaught = true
}
assert(attrErrCaught, "getattr on missing attr should raise AttributeError catchable by : AttributeError")
excErrCaught = false
try {
  v = getattr(p, "still_missing")
} catch e : Exception {
  excErrCaught = true
}
assert(excErrCaught, "AttributeError should be catchable by : Exception (MRO parent)")

# Test 3: repr (unambiguous representation)
assert(repr("hello") == '"hello"', "repr of string should include quotes, got: " + repr("hello"))
assert(repr(42) == "42")
assert(repr("a\"b") == "\"a\\\"b\"", "repr must escape embedded double quote")
assert(repr("a\\b") == "\"a\\\\b\"", "repr must escape backslash")
assert(repr("line\nbreak") == "\"line\\nbreak\"", "repr must escape newline")

# Test 4: hash
h = hash("hello")
assert(type(h).name == "int", "hash should return int")

# Test 5: id (object identity)
x = 42
y = 42
# id returns object identity
ix = id(x)
assert(type(ix).name == "int", "id should return int")

# Test 6: hex/oct/bin
assert(hex(255) == "0xff", "hex(255) should be 0xff, got: " + hex(255))
assert(oct(8) == "0o10", "oct(8) should be 0o10, got: " + oct(8))
assert(bin(10) == "0b1010", "bin(10) should be 0b1010, got: " + bin(10))

# Test 7: sorted returns new sorted list
nums = [3, 1, 4, 1, 5, 9, 2, 6]
sorted_nums = sorted(nums)
assert(sorted_nums[0] == 1)
assert(sorted_nums[7] == 9)
# original unchanged
assert(nums[0] == 3, "original list should not be modified by sorted()")

# Test 8: sorted with reverse
assert(sorted([3, 1, 2], reverse=true)[0] == 3)

# Test 9: reversed returns iterator
lst = [1, 2, 3]
rev = list(reversed(lst))  # convert iterator to list
assert(rev[0] == 3)
assert(rev[2] == 1)

# Test 10: enumerate
for pair : enumerate(["a", "b", "c"]) {
  i = pair[0]
  v = pair[1]
  if i == 0 { assert(v == "a") }
  if i == 1 { assert(v == "b") }
  if i == 2 { assert(v == "c") }
}

# Test 11: enumerate with start
for pair : enumerate(["x", "y"], 10) {
  if pair[0] == 10 { assert(pair[1] == "x") }
  if pair[0] == 11 { assert(pair[1] == "y") }
}

# Test 12: zip
for items : zip([1, 2], ["a", "b"], [true, false]) {
  assert(type(items).name == "list")
}

# Test 13: map (global function)
squared = list(map(function(x) { return x * x }, [1, 2, 3]))
assert(squared[0] == 1)
assert(squared[1] == 4)
assert(squared[2] == 9)

# Test 14: filter
evens = list(filter(function(x) { return x % 2 == 0 }, [1, 2, 3, 4, 5, 6]))
assert(evens.len == 3)
assert(evens[0] == 2)

# Test 15: sum
assert(sum([1, 2, 3, 4, 5]) == 15)
assert(sum([1.5, 2.5]) == 4.0)
assert(sum([]) == 0)  # empty list returns 0
assert(sum([1, 2, 3], 10) == 16)  # with start value
assert(sum(iter([1, 2, 3])) == 6)  # lazy iterator sum
assert(sum(map(function(x) { return x * x }, [1, 2, 3])) == 14)  # sum of map iterator
assert(sum(range(5)) == 10)  # sum of range iterator
assert(sum(reversed([1, 2, 3])) == 6)  # sum of reversed iterator

# Test 16: iter and next
it = iter([1, 2, 3])
assert(next(it) == 1)
assert(next(it) == 2)
assert(next(it) == 3)
try {
  next(it)
  assert(false, "next on exhausted should throw StopIteration")
} catch e : StopIteration {
  # expected
} catch e {
  assert(false, "should throw StopIteration, got: " + type(e).name)
}

# Test 17: callable
assert(callable(print) == true)
assert(callable(42) == false)
function Foo() { return 1 }
assert(callable(Foo) == true)

# Test 18: println and eprint
println("hello")  # should print "hello\n"
eprint("error")   # should print to stderr

# Test 19: format
result = format(3.14159, ".2f")
assert(result == "3.14", "format should format number, got: " + result)

# Test 20: file access lives exclusively in fs.open (no builtin alias)
import fs
fs.writeFile("/tmp/test_open_alias.txt", "hello")
f = fs.open("/tmp/test_open_alias.txt", "r")
assert(f.read() == "hello")
f.close()
fs.removeFile("/tmp/test_open_alias.txt")
# bare open() gets the guiding NameError
openGuided = false
try {
  open("/tmp/test_open_alias.txt")
} catch e : NameError {
  openGuided = e.message.find("fs.open") >= 0
}
assert(openGuided, "bare open() must guide to fs.open")

print("test_builtin_new_interfaces: all tests passed")
