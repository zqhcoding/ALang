#!al
function TestUninitVarError() {
  x : int
  <: x
  x = 10
}
TestUninitVarError()