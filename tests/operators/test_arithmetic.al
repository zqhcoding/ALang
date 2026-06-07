#!al
# Test arithmetic operators: +, -, *, /, %

function TestAddition() {
  <: "Test addition (+):\n"

  # Integer addition
  intAdd = 10 + 20
  <: %"  10 + 20 = {intAdd}\n"

  # Float addition
  floatAdd = 3.14 + 2.86
  <: %"  3.14 + 2.86 = {floatAdd}\n"

  # Mixed addition
  mixedAdd = 10 + 3.5
  <: %"  10 + 3.5 = {mixedAdd}\n"

  # Negative addition
  negAdd = -5 + 10
  <: %"  -5 + 10 = {negAdd}\n"

  # Chain addition
  chainAdd = 1 + 2 + 3 + 4
  <: %"  1 + 2 + 3 + 4 = {chainAdd}\n"

  assert(intAdd == 30)
  if intAdd == 30 {
    <: "  PASS: addition works\n"
  }
}

function TestSubtraction() {
  <: "\nTest subtraction (-):\n"

  # Integer subtraction
  intSub = 20 - 10
  <: %"  20 - 10 = {intSub}\n"

  # Float subtraction
  floatSub = 3.14 - 1.14
  <: %"  3.14 - 1.14 = {floatSub}\n"

  # Mixed subtraction
  mixedSub = 10.5 - 5
  <: %"  10.5 - 5 = {mixedSub}\n"

  # Negative subtraction
  negSub = 5 - 10
  <: %"  5 - 10 = {negSub}\n"

  # Chain subtraction
  chainSub = 100 - 20 - 10 - 5
  <: %"  100 - 20 - 10 - 5 = {chainSub}\n"

  assert(intSub == 10)
  if intSub == 10 {
    <: "  PASS: subtraction works\n"
  }
}

function TestMultiplication() {
  <: "\nTest multiplication (*):\n"

  # Integer multiplication
  intMul = 10 * 5
  <: %"  10 * 5 = {intMul}\n"

  # Float multiplication
  floatMul = 2.5 * 4.0
  <: %"  2.5 * 4.0 = {floatMul}\n"

  # Mixed multiplication
  mixedMul = 10 * 2.5
  <: %"  10 * 2.5 = {mixedMul}\n"

  # By zero
  zeroMul = 100 * 0
  <: %"  100 * 0 = {zeroMul}\n"

  # Chain multiplication
  chainMul = 2 * 3 * 4
  <: %"  2 * 3 * 4 = {chainMul}\n"

  assert(intMul == 50)
  if intMul == 50 {
    <: "  PASS: multiplication works\n"
  }
}

function TestDivision() {
  <: "\nTest division (/):\n"

  # Integer division
  intDiv = 20 / 5
  <: %"  20 / 5 = {intDiv}\n"

  # Float division
  floatDiv = 3.14 / 1.57
  <: %"  3.14 / 1.57 = {floatDiv}\n"

  # Mixed division
  mixedDiv = 10 / 2.5
  <: %"  10 / 2.5 = {mixedDiv}\n"

  # Division with remainder (float result)
  remDiv = 10 / 3
  <: %"  10 / 3 = {remDiv}\n"

  # Chain division
  chainDiv = 100 / 10 / 2
  <: %"  100 / 10 / 2 = {chainDiv}\n"

  assert(intDiv == 4)
  if intDiv == 4 {
    <: "  PASS: division works\n"
  }
}

function TestModulo() {
  <: "\nTest modulo (%):\n"

  # Basic modulo
  mod1 = 10 % 3
  <: %"  10 % 3 = {mod1}\n"

  # Modulo with larger divisor
  mod2 = 10 % 20
  <: %"  10 % 20 = {mod2}\n"

  # Modulo zero remainder
  mod3 = 20 % 5
  <: %"  20 % 5 = {mod3}\n"

  # Larger numbers
  mod4 = 100 % 7
  <: %"  100 % 7 = {mod4}\n"

  assert(mod1 == 1)
  if mod1 == 1 {
    <: "  PASS: modulo works\n"
  } else {
    <: "  FAIL: modulo not implemented or broken\n"
  }
}

function TestMixedOperations() {
  <: "\nTest mixed arithmetic operations:\n"

  # Mixed + and -
  mix1 = 10 + 5 - 3
  <: %"  10 + 5 - 3 = {mix1}\n"

  # Mixed * and /
  mix2 = 100 / 5 * 2
  <: %"  100 / 5 * 2 = {mix2}\n"

  # Complex expression
  complex = 10 + 5 * 2 - 8 / 4
  <: %"  10 + 5 * 2 - 8 / 4 = {complex}\n"

  # Operator precedence handles grouping automatically
  # Note: (expr) is a single-element array in A-Lang, not expression grouping
  # Use proper precedence instead: 10 + 5 * 2 is evaluated as 10 + (5 * 2)
  precTest = 10 + 5 * 2
  <: %"  10 + 5 * 2 = {precTest} (precedence: 10 + (5*2) = 20)\n"

  assert(mix1 == 12)
  if mix1 == 12 {
    <: "  PASS: mixed operations work\n"
  }
}

<: "=== Arithmetic Operator Tests ===\n"
TestAddition()
TestSubtraction()
TestMultiplication()
TestDivision()
TestModulo()
TestMixedOperations()
<: "\n=== All Tests Completed ===\n"