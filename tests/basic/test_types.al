#!al
# Test type inference for int, float, string, bool

function test_int_type() {
  <: "Test int type:\n"

  # Integer literals
  int_val = 42
  <: %"  int_val = {int_val}\n"

  # Integer from expression
  int_expr = 10 + 20
  <: %"  int_expr = {int_expr}\n"

  # Negative integer
  neg_int = -15
  <: %"  neg_int = {neg_int}\n"

  # Large integer
  big_int = 1000000
  <: %"  big_int = {big_int}\n"

  assert(int_val == 42)
  if int_val == 42 {
    <: "  PASS: int type works\n"
  }
}

function test_float_type() {
  <: "\nTest float type:\n"

  # Float literals
  float_val = 3.14159
  <: %"  float_val = {float_val}\n"

  # Float from expression
  float_expr = 1.5 + 2.5
  <: %"  float_expr = {float_expr}\n"

  # Negative float
  neg_float = -2.718
  <: %"  neg_float = {neg_float}\n"

  # Small float
  small_float = 0.001
  <: %"  small_float = {small_float}\n"

  assert(float_val > 3.0)
  if float_val > 3.0 {
    <: "  PASS: float type works\n"
  }
}

function test_string_type() {
  <: "\nTest string type:\n"

  # String literals
  str_val = "hello"
  <: %"  str_val = {str_val}\n"

  # Empty string
  empty_str = ""
  <: %"  empty_str = {empty_str}\n"

  # String from expression (concat)
  str_expr = "hello" + " world"
  <: %"  str_expr = {str_expr}\n"

  # String with spaces
  spaced_str = "  spaces  "
  <: %"  spaced_str = {spaced_str}\n"

  assert(str_val == "hello")
  if str_val == "hello" {
    <: "  PASS: string type works\n"
  }
}

function test_bool_type() {
  <: "\nTest bool type:\n"

  # Boolean literals
  bool_true = true
  <: %"  bool_true = {bool_true}\n"

  bool_false = false
  <: %"  bool_false = {bool_false}\n"

  # Boolean from expression
  bool_expr1 = 5 > 3
  <: %"  5 > 3 = {bool_expr1}\n"

  bool_expr2 = 5 < 3
  <: %"  5 < 3 = {bool_expr2}\n"

  bool_expr3 = 5 == 5
  <: %"  5 == 5 = {bool_expr3}\n"

  assert(bool_true)
  if bool_true {
    <: "  PASS: bool type works\n"
  }
}

function test_mixed_type_operations() {
  <: "\nTest mixed type operations:\n"

  # int + float = float
  mixed1 = 10 + 3.5
  <: %"  10 + 3.5 = {mixed1}\n"

  # float + int = float
  mixed2 = 2.5 + 5
  <: %"  2.5 + 5 = {mixed2}\n"

  # Comparison with mixed types
  mixed_cmp = 10.0 == 10
  <: %"  10.0 == 10 = {mixed_cmp}\n"

  assert(mixed1 == 13.5)
  if mixed1 == 13.5 {
    <: "  PASS: mixed type operations work\n"
  }
}

<: "=== Type Tests ===\n"
test_int_type()
test_float_type()
test_string_type()
test_bool_type()
test_mixed_type_operations()
<: "\n=== All Tests Completed ===\n"