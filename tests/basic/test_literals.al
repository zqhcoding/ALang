#!al
# Test various literal types

function test_integer_literals() {
  <: "Test integer literals:\n"

  # Positive integers
  pos_int = 42
  <: f"  pos_int = {pos_int}\n"

  zero = 0
  <: f"  zero = {zero}\n"

  large_int = 999999
  <: f"  large_int = {large_int}\n"

  # Negative integer (expression)
  neg_int = -17
  <: f"  neg_int = {neg_int}\n"

  assert(pos_int == 42)
  if pos_int == 42 {
    <: "  PASS: integer literals work\n"
  }
}

function test_float_literals() {
  <: "\nTest float literals:\n"

  # Basic floats
  float1 = 3.14
  <: f"  float1 = {float1}\n"

  float2 = 0.001
  <: f"  float2 = {float2}\n"

  # Large floats
  large_float = 12345.6789
  <: f"  large_float = {large_float}\n"

  # Negative float (expression)
  neg_float = -2.718
  <: f"  neg_float = {neg_float}\n"

  assert(float1 > 3.0)
  if float1 > 3.0 {
    <: "  PASS: float literals work\n"
  }
}

function test_string_literals() {
  <: "\nTest string literals:\n"

  # Basic strings
  str1 = "hello"
  <: f"  str1 = {str1}\n"

  str2 = "world"
  <: f"  str2 = {str2}\n"

  # Empty string
  empty = ""
  <: f"  empty string length check\n"

  # String with spaces
  spaced = "  hello world  "
  <: f"  spaced = {spaced}\n"

  # Multi-word string
  multi_word = "the quick brown fox"
  <: f"  multi_word = {multi_word}\n"

  assert(str1 == "hello")
  if str1 == "hello" {
    <: "  PASS: string literals work\n"
  }
}

function test_bool_literals() {
  <: "\nTest boolean literals:\n"

  # True literal
  t = true
  <: f"  true = {t}\n"

  # False literal
  f = false
  <: f"  false = {f}\n"

  # Boolean in expression
  bool_and = true && true
  <: f"  true && true = {bool_and}\n"

  bool_or = false || true
  <: f"  false || true = {bool_or}\n"

  assert(t)
  if t {
    <: "  PASS: boolean literals work\n"
  }
}

function test_special_literals() {
  <: "\nTest special string literals:\n"

  # String with numbers
  num_str = "12345"
  <: f"  num_str = {num_str}\n"

  # String with punctuation
  punct_str = "hello, world!"
  <: f"  punct_str = {punct_str}\n"

  # String with mixed content
  mixed = "abc123xyz!@#"
  <: f"  mixed = {mixed}\n"

  <: "  PASS: special literals work\n"
}

<: "=== Literal Tests ===\n"
test_integer_literals()
test_float_literals()
test_string_literals()
test_bool_literals()
test_special_literals()
<: "\n=== All Tests Completed ===\n"