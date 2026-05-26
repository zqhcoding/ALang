#!al
# Test unary operator functionality

function test_unary_minus() {
  <: "Test unary minus:\n"

  x = 10
  y = -x
  <: f"  -{x} = {y}\n"
  assert(y == -10)
  if y == -10 {
    <: "  PASS: -10 == -10\n"
  } else {
    <: f"  FAIL: {y} != -10\n"
  }

  # Note: A-Lang uses (expr) as list syntax, not grouping
  # Use variable for nested unary instead
  neg5 = -5
  z = -neg5
  <: f"  -(-5) = {z}\n"
  assert(z == 5)
  if z == 5 {
    <: "  PASS: 5 == 5\n"
  } else {
    <: f"  FAIL: {z} != 5\n"
  }

  sum = 10 + 20
  a = -sum
  <: f"  -(10 + 20) = {a}\n"
  assert(a == -30)
  if a == -30 {
    <: "  PASS: -30 == -30\n"
  } else {
    <: f"  FAIL: {a} != -30\n"
  }
}

<: "=== Unary Operator Tests ===\n"
test_unary_minus()
<: "\n=== Tests Completed ===\n"