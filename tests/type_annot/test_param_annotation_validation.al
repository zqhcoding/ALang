#!al
# Parameter annotations are real constraints (SPEC 3.3.4): mismatches throw
# a catchable TypeError at the call site; class annotations match via MRO.
function Greet(name : str, times : int) {
  return %"hi {name} x{times}"
}

assert(Greet("al", 2) == "hi al x2", "annotated params pass matching args")

try {
  Greet(3, "x")
  assert(false, "str/int mismatch must throw")
} catch e : TypeError {
  assert(e.message.find("parameter 'name' expects 'str', got 'int'") >= 0, %"wrong message: {e.message}")
}

# Class annotation: subclass satisfies the check via the parent chain.
class Animal {
  name = "?"
}

class Dog(Animal) {
}

function Register(pet : Dog) {
  return %"registered {pet.name}"
}

assert(Register(Dog()) == "registered ?", "class annotation accepts the class")

try {
  Register("not-a-dog")
  assert(false, "class mismatch must throw")
} catch e : TypeError {
  assert(e.message.find("expects class 'Dog'") >= 0, %"wrong message: {e.message}")
}

# Methods validate too.
class Box {
  v = 0
}

class Holder {
  function Set(b : Box, n : int) {
    b.v = n
  }
}

Holder().Set(Box(), 5)
try {
  Holder().Set("junk", 5)
  assert(false, "method class mismatch must throw")
} catch e : TypeError {
  assert(e.message.find("expects class 'Box'") >= 0, %"wrong message: {e.message}")
}

print("PASS param annotation validation")
