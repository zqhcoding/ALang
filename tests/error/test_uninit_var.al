#!al
function test_uninit_var_error() {
  x : int
  <: x
  x = 10
}
test_uninit_var_error()