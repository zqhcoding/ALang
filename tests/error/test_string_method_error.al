#!al
# Test: string method errors

function TestFindNonString() {
  s = "hello"
  s.find(42)
}
function TestUnknownMethod() {
  s = "hello"
  s.UnknownMethod()
}
function TestReplaceWrongArgs() {
  s = "hello"
  s.replace("l")
}
function TestRepeatNonInt() {
  s = "hello"
  s.repeat("x")
}
function TestSliceStepZero() {
  s = "hello"
  s.slice(0, 5, 0)
}
TestFindNonString()
