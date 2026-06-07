#!al
# Test: dict method errors

function TestPopKeyNotFound() {
  d = {"a": 1}
  d.pop("nonexistent")
}
function TestMapNonFunc() {
  d = {"a": 1}
  d.map(42)
}
function TestFilterNonFunc() {
  d = {"a": 1}
  d.filter(42)
}
TestPopKeyNotFound()
