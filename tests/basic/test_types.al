#!al
# Test type inference for int, float, string, bool

function TestIntType() {
  <: "Test int type:\n"

  # Integer literals
  intVal = 42
  <: %"  int_val = {intVal}\n"

  # Integer from expression
  intExpr = 10 + 20
  <: %"  int_expr = {intExpr}\n"

  # Negative integer
  negInt = -15
  <: %"  neg_int = {negInt}\n"

  # Large integer
  bigInt = 1000000
  <: %"  big_int = {bigInt}\n"

  assert(intVal == 42)
  if intVal == 42 {
    <: "  PASS: int type works\n"
  }
}

function TestFloatType() {
  <: "\nTest float type:\n"

  # Float literals
  floatVal = 3.14159
  <: %"  float_val = {floatVal}\n"

  # Float from expression
  floatExpr = 1.5 + 2.5
  <: %"  float_expr = {floatExpr}\n"

  # Negative float
  negFloat = -2.718
  <: %"  neg_float = {negFloat}\n"

  # Small float
  smallFloat = 0.001
  <: %"  small_float = {smallFloat}\n"

  assert(floatVal > 3.0)
  if floatVal > 3.0 {
    <: "  PASS: float type works\n"
  }
}

function TestStringType() {
  <: "\nTest string type:\n"

  # String literals
  strVal = "hello"
  <: %"  str_val = {strVal}\n"

  # Empty string
  emptyStr = ""
  <: %"  empty_str = {emptyStr}\n"

  # String from expression (concat)
  strExpr = "hello" + " world"
  <: %"  str_expr = {strExpr}\n"

  # String with spaces
  spacedStr = "  spaces  "
  <: %"  spaced_str = {spacedStr}\n"

  assert(strVal == "hello")
  if strVal == "hello" {
    <: "  PASS: string type works\n"
  }
}

function TestBoolType() {
  <: "\nTest bool type:\n"

  # Boolean literals
  boolTrue = true
  <: %"  bool_true = {boolTrue}\n"

  boolFalse = false
  <: %"  bool_false = {boolFalse}\n"

  # Boolean from expression
  boolExpr1 = 5 > 3
  <: %"  5 > 3 = {boolExpr1}\n"

  boolExpr2 = 5 < 3
  <: %"  5 < 3 = {boolExpr2}\n"

  boolExpr3 = 5 == 5
  <: %"  5 == 5 = {boolExpr3}\n"

  assert(boolTrue)
  if boolTrue {
    <: "  PASS: bool type works\n"
  }
}

function TestMixedTypeOperations() {
  <: "\nTest mixed type operations:\n"

  # int + float = float
  mixed1 = 10 + 3.5
  <: %"  10 + 3.5 = {mixed1}\n"

  # float + int = float
  mixed2 = 2.5 + 5
  <: %"  2.5 + 5 = {mixed2}\n"

  # Comparison with mixed types
  mixedCmp = 10.0 == 10
  <: %"  10.0 == 10 = {mixedCmp}\n"

  assert(mixed1 == 13.5)
  if mixed1 == 13.5 {
    <: "  PASS: mixed type operations work\n"
  }
}

<: "=== Type Tests ===\n"
TestIntType()
TestFloatType()
TestStringType()
TestBoolType()
TestMixedTypeOperations()
<: "\n=== All Tests Completed ===\n"