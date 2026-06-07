#!al
# Test: array method errors (standalone cases, one error per run)

function TestPopEmpty() {
  arr = []
  arr.pop()
}
function TestMapNonFunc() {
  arr = [1, 2, 3]
  arr.map(42)
}
function TestFirstEmpty() {
  arr = []
  arr.first()
}
function TestLastEmpty() {
  arr = []
  arr.last()
}
function TestMinEmpty() {
  arr = []
  arr.min()
}
function TestMaxEmpty() {
  arr = []
  arr.max()
}
TestPopEmpty()
