#!al
# Test unary operator functionality

function TestUnaryMinus() {
  <: "Test unary minus:\n"

  x = 10
  y = -x
  <: %"  -{x} = {y}\n"
  assert(y == -10)
  if y == -10 {
    <: "  PASS: -10 == -10\n"
  } else {
    <: %"  FAIL: {y} != -10\n"
  }

  # Note: A-Lang uses (expr) as list syntax, not grouping
  # Use variable for nested unary instead
  neg5 = -5
  z = -neg5
  <: %"  -(-5) = {z}\n"
  assert(z == 5)
  if z == 5 {
    <: "  PASS: 5 == 5\n"
  } else {
    <: %"  FAIL: {z} != 5\n"
  }

  sum = 10 + 20
  a = -sum
  <: %"  -(10 + 20) = {a}\n"
  assert(a == -30)
  if a == -30 {
    <: "  PASS: -30 == -30\n"
  } else {
    <: %"  FAIL: {a} != -30\n"
  }
}

<: "=== Unary Operator Tests ===\n"
TestUnaryMinus()
<: "\n=== Tests Completed ===\n"