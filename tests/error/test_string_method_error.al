#!al
# Test: string method errors

function test_find_non_string() {
  s = "hello"
  s.find(42)
}
function test_unknown_method() {
  s = "hello"
  s.unknown_method()
}
function test_replace_wrong_args() {
  s = "hello"
  s.replace("l")
}
function test_repeat_non_int() {
  s = "hello"
  s.repeat("x")
}
function test_slice_step_zero() {
  s = "hello"
  s.slice(0, 5, 0)
}
test_find_non_string()
