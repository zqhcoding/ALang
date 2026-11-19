#!al

# reduce

function Add(a, b) {
  return a + b
}
lst = [1, 2, 3, 4]
assert(lst.reduce(Add) == 10)
assert(lst.reduce(Add, 100) == 110)
<: "PASS: reduce\n"
