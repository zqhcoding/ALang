#!al
# Test: set method errors

function TestPopEmpty() {
  s = set()
  s.pop()
}
function TestMapNonFunc() {
  s = {1, 2}
  s.map(42)
}
function TestFilterNonFunc() {
  s = {1, 2}
  s.filter(42)
}
TestPopEmpty()
