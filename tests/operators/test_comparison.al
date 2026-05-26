#!al
# Test comparison operators: ==, !=, <, >, <=, >=

function test_equality() {
  <: "Test equality (==):\n"

  # Integer equality
  eq1 = 10 == 10
  <: f"  10 == 10 = {eq1}\n"

  eq2 = 10 == 20
  <: f"  10 == 20 = {eq2}\n"

  # Float equality
  eq3 = 3.14 == 3.14
  <: f"  3.14 == 3.14 = {eq3}\n"

  # Mixed equality
  eq4 = 10 == 10.0
  <: f"  10 == 10.0 = {eq4}\n"

  # String equality
  eq5 = "hello" == "hello"
  <: f"  \"hello\" == \"hello\" = {eq5}\n"

  eq6 = "hello" == "world"
  <: f"  \"hello\" == \"world\" = {eq6}\n"

  assert(eq1)
  if eq1 {
    <: "  PASS: equality works\n"
  }
}

function test_inequality() {
  <: "\nTest inequality (!=):\n"

  # Integer inequality
  neq1 = 10 != 20
  <: f"  10 != 20 = {neq1}\n"

  neq2 = 10 != 10
  <: f"  10 != 10 = {neq2}\n"

  # Float inequality
  neq3 = 3.14 != 2.71
  <: f"  3.14 != 2.71 = {neq3}\n"

  # String inequality
  neq4 = "hello" != "world"
  <: f"  \"hello\" != \"world\" = {neq4}\n"

  assert(neq1)
  if neq1 {
    <: "  PASS: inequality works\n"
  }
}

function test_less_than() {
  <: "\nTest less than (<):\n"

  # Integer less than
  lt1 = 5 < 10
  <: f"  5 < 10 = {lt1}\n"

  lt2 = 10 < 5
  <: f"  10 < 5 = {lt2}\n"

  lt3 = 10 < 10
  <: f"  10 < 10 = {lt3}\n"

  # Float less than
  lt4 = 1.5 < 2.5
  <: f"  1.5 < 2.5 = {lt4}\n"

  # Mixed less than
  lt5 = 5 < 5.5
  <: f"  5 < 5.5 = {lt5}\n"

  assert(lt1)
  if lt1 {
    <: "  PASS: less than works\n"
  }
}

function test_greater_than() {
  <: "\nTest greater than (>):\n"

  # Integer greater than
  gt1 = 10 > 5
  <: f"  10 > 5 = {gt1}\n"

  gt2 = 5 > 10
  <: f"  5 > 10 = {gt2}\n"

  gt3 = 10 > 10
  <: f"  10 > 10 = {gt3}\n"

  # Float greater than
  gt4 = 2.5 > 1.5
  <: f"  2.5 > 1.5 = {gt4}\n"

  # Mixed greater than
  gt5 = 5.5 > 5
  <: f"  5.5 > 5 = {gt5}\n"

  assert(gt1)
  if gt1 {
    <: "  PASS: greater than works\n"
  }
}

function test_less_equal() {
  <: "\nTest less or equal (<=):\n"

  # Integer less or equal
  le1 = 5 <= 10
  <: f"  5 <= 10 = {le1}\n"

  le2 = 10 <= 10
  <: f"  10 <= 10 = {le2}\n"

  le3 = 15 <= 10
  <: f"  15 <= 10 = {le3}\n"

  # Float less or equal
  le4 = 1.5 <= 2.5
  <: f"  1.5 <= 2.5 = {le4}\n"

  le5 = 2.5 <= 2.5
  <: f"  2.5 <= 2.5 = {le5}\n"

  assert(le1 && le2)
  if le1 && le2 {
    <: "  PASS: less or equal works\n"
  }
}

function test_greater_equal() {
  <: "\nTest greater or equal (>=):\n"

  # Integer greater or equal
  ge1 = 10 >= 5
  <: f"  10 >= 5 = {ge1}\n"

  ge2 = 10 >= 10
  <: f"  10 >= 10 = {ge2}\n"

  ge3 = 5 >= 10
  <: f"  5 >= 10 = {ge3}\n"

  # Float greater or equal
  ge4 = 2.5 >= 1.5
  <: f"  2.5 >= 1.5 = {ge4}\n"

  ge5 = 2.5 >= 2.5
  <: f"  2.5 >= 2.5 = {ge5}\n"

  assert(ge1 && ge2)
  if ge1 && ge2 {
    <: "  PASS: greater or equal works\n"
  }
}

function test_chained_comparison() {
  <: "\nTest chained comparisons:\n"

  # Chain in if condition
  x = 5
  assert(0 < x && x < 10)
  if 0 < x && x < 10 {
    <: "  PASS: 0 < x < 10 is true for x=5\n"
  }

  # Chain in expression
  y = 15
  in_range = y >= 10 && y <= 20
  <: f"  y=15 in [10,20]: {in_range}\n"

  assert(in_range)
  if in_range {
    <: "  PASS: chained comparison works\n"
  }
}

<: "=== Comparison Operator Tests ===\n"
test_equality()
test_inequality()
test_less_than()
test_greater_than()
test_less_equal()
test_greater_equal()
test_chained_comparison()
<: "\n=== All Tests Completed ===\n"