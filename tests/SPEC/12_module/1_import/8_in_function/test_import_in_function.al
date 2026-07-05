#!al
function GetValue() {
  import helper
  return helper.value
}
function Compute(a, b) {
  import helper
  return helper.add(a, b)
}
assert(GetValue() == 42)
assert(Compute(10, 20) == 30)
