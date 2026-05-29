#!al
# Test compile-time type inference errors (negative tests)
# These should produce compile-time errors

function test_int_str_mismatch() {
  x : int = "hello"
  <: "PASS\n"
}

function test_str_int_mismatch() {
  x : str = 42
  <: "PASS\n"
}

function test_float_bool_mismatch() {
  x : float = true
  <: "PASS\n"
}

function test_bool_int_mismatch() {
  x : bool = 1
  <: "PASS\n"
}

function test_list_str_with_int() {
  x : list[str] = [1, 2, 3]
  <: "PASS\n"
}

function test_list_int_with_str() {
  x : list[int] = ["a", "b"]
  <: "PASS\n"
}

function test_postfix_mismatch() {
  x = "hello" : int
  <: "PASS\n"
}

test_int_str_mismatch()
test_str_int_mismatch()
test_float_bool_mismatch()
test_bool_int_mismatch()
test_list_str_with_int()
test_list_int_with_str()
test_postfix_mismatch()
<: "All done\n"
