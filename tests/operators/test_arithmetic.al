#!al
# Test arithmetic operators: +, -, *, /, %

function test_addition() {
  <: "Test addition (+):\n"

  # Integer addition
  int_add = 10 + 20
  <: %"  10 + 20 = {int_add}\n"

  # Float addition
  float_add = 3.14 + 2.86
  <: %"  3.14 + 2.86 = {float_add}\n"

  # Mixed addition
  mixed_add = 10 + 3.5
  <: %"  10 + 3.5 = {mixed_add}\n"

  # Negative addition
  neg_add = -5 + 10
  <: %"  -5 + 10 = {neg_add}\n"

  # Chain addition
  chain_add = 1 + 2 + 3 + 4
  <: %"  1 + 2 + 3 + 4 = {chain_add}\n"

  assert(int_add == 30)
  if int_add == 30 {
    <: "  PASS: addition works\n"
  }
}

function test_subtraction() {
  <: "\nTest subtraction (-):\n"

  # Integer subtraction
  int_sub = 20 - 10
  <: %"  20 - 10 = {int_sub}\n"

  # Float subtraction
  float_sub = 3.14 - 1.14
  <: %"  3.14 - 1.14 = {float_sub}\n"

  # Mixed subtraction
  mixed_sub = 10.5 - 5
  <: %"  10.5 - 5 = {mixed_sub}\n"

  # Negative subtraction
  neg_sub = 5 - 10
  <: %"  5 - 10 = {neg_sub}\n"

  # Chain subtraction
  chain_sub = 100 - 20 - 10 - 5
  <: %"  100 - 20 - 10 - 5 = {chain_sub}\n"

  assert(int_sub == 10)
  if int_sub == 10 {
    <: "  PASS: subtraction works\n"
  }
}

function test_multiplication() {
  <: "\nTest multiplication (*):\n"

  # Integer multiplication
  int_mul = 10 * 5
  <: %"  10 * 5 = {int_mul}\n"

  # Float multiplication
  float_mul = 2.5 * 4.0
  <: %"  2.5 * 4.0 = {float_mul}\n"

  # Mixed multiplication
  mixed_mul = 10 * 2.5
  <: %"  10 * 2.5 = {mixed_mul}\n"

  # By zero
  zero_mul = 100 * 0
  <: %"  100 * 0 = {zero_mul}\n"

  # Chain multiplication
  chain_mul = 2 * 3 * 4
  <: %"  2 * 3 * 4 = {chain_mul}\n"

  assert(int_mul == 50)
  if int_mul == 50 {
    <: "  PASS: multiplication works\n"
  }
}

function test_division() {
  <: "\nTest division (/):\n"

  # Integer division
  int_div = 20 / 5
  <: %"  20 / 5 = {int_div}\n"

  # Float division
  float_div = 3.14 / 1.57
  <: %"  3.14 / 1.57 = {float_div}\n"

  # Mixed division
  mixed_div = 10 / 2.5
  <: %"  10 / 2.5 = {mixed_div}\n"

  # Division with remainder (float result)
  rem_div = 10 / 3
  <: %"  10 / 3 = {rem_div}\n"

  # Chain division
  chain_div = 100 / 10 / 2
  <: %"  100 / 10 / 2 = {chain_div}\n"

  assert(int_div == 4)
  if int_div == 4 {
    <: "  PASS: division works\n"
  }
}

function test_modulo() {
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

function test_mixed_operations() {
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
  prec_test = 10 + 5 * 2
  <: %"  10 + 5 * 2 = {prec_test} (precedence: 10 + (5*2) = 20)\n"

  assert(mix1 == 12)
  if mix1 == 12 {
    <: "  PASS: mixed operations work\n"
  }
}

<: "=== Arithmetic Operator Tests ===\n"
test_addition()
test_subtraction()
test_multiplication()
test_division()
test_modulo()
test_mixed_operations()
<: "\n=== All Tests Completed ===\n"