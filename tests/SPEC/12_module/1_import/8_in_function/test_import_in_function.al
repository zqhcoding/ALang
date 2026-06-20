#!al
function getValue() {
  import helper
  return helper.value
}
function compute(a, b) {
  import helper
  return helper.add(a, b)
}
assert(getValue() == 42)
assert(compute(10, 20) == 30)
