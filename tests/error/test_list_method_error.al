#!al
# Test: list method errors (standalone cases, one error per run)

function TestPopEmpty() {
  lst = []
  lst.pop()
}
function TestMapNonFunc() {
  lst = [1, 2, 3]
  lst.map(42)
}
function TestFirstEmpty() {
  lst = []
  lst.first()
}
function TestLastEmpty() {
  lst = []
  lst.last()
}
function TestMinEmpty() {
  lst = []
  lst.min()
}
function TestMaxEmpty() {
  lst = []
  lst.max()
}
TestPopEmpty()
