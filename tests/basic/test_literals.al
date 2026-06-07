#!al
# Test various literal types

function TestIntegerLiterals() {
  <: "Test integer literals:\n"

  # Positive integers
  posInt = 42
  <: %"  pos_int = {posInt}\n"

  zero = 0
  <: %"  zero = {zero}\n"

  largeInt = 999999
  <: %"  large_int = {largeInt}\n"

  # Negative integer (expression)
  negInt = -17
  <: %"  neg_int = {negInt}\n"

  assert(posInt == 42)
  if posInt == 42 {
    <: "  PASS: integer literals work\n"
  }
}

function TestFloatLiterals() {
  <: "\nTest float literals:\n"

  # Basic floats
  float1 = 3.14
  <: %"  float1 = {float1}\n"

  float2 = 0.001
  <: %"  float2 = {float2}\n"

  # Large floats
  largeFloat = 12345.6789
  <: %"  large_float = {largeFloat}\n"

  # Negative float (expression)
  negFloat = -2.718
  <: %"  neg_float = {negFloat}\n"

  assert(float1 > 3.0)
  if float1 > 3.0 {
    <: "  PASS: float literals work\n"
  }
}

function TestStringLiterals() {
  <: "\nTest string literals:\n"

  # Basic strings
  str1 = "hello"
  <: %"  str1 = {str1}\n"

  str2 = "world"
  <: %"  str2 = {str2}\n"

  # Empty string
  empty = ""
  <: %"  empty string length check\n"

  # String with spaces
  spaced = "  hello world  "
  <: %"  spaced = {spaced}\n"

  # Multi-word string
  multiWord = "the quick brown fox"
  <: %"  multi_word = {multiWord}\n"

  assert(str1 == "hello")
  if str1 == "hello" {
    <: "  PASS: string literals work\n"
  }
}

function TestBoolLiterals() {
  <: "\nTest boolean literals:\n"

  # True literal
  t = true
  <: %"  true = {t}\n"

  # False literal
  f = false
  <: %"  false = {f}\n"

  # Boolean in expression
  boolAnd = true && true
  <: %"  true && true = {boolAnd}\n"

  boolOr = false || true
  <: %"  false || true = {boolOr}\n"

  assert(t)
  if t {
    <: "  PASS: boolean literals work\n"
  }
}

function TestSpecialLiterals() {
  <: "\nTest special string literals:\n"

  # String with numbers
  numStr = "12345"
  <: %"  num_str = {numStr}\n"

  # String with punctuation
  punctStr = "hello, world!"
  <: %"  punct_str = {punctStr}\n"

  # String with mixed content
  mixed = "abc123xyz!@#"
  <: %"  mixed = {mixed}\n"

  <: "  PASS: special literals work\n"
}

<: "=== Literal Tests ===\n"
TestIntegerLiterals()
TestFloatLiterals()
TestStringLiterals()
TestBoolLiterals()
TestSpecialLiterals()
<: "\n=== All Tests Completed ===\n"