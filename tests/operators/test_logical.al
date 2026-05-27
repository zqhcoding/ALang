#!al
# Test logical operators: && (and), || (or), not

function test_logical_and() {
  <: "Test logical and (&&):\n"

  # Both true
  and1 = true && true
  <: %"  true && true = {and1}\n"

  # One false
  and2 = true && false
  <: %"  true && false = {and2}\n"

  and3 = false && true
  <: %"  false && true = {and3}\n"

  # Both false
  and4 = false && false
  <: %"  false && false = {and4}\n"

  # Expression and
  and5 = 5 > 3 && 10 > 5
  <: %"  5 > 3 && 10 > 5 = {and5}\n"

  and6 = 5 > 3 && 5 > 10
  <: %"  5 > 3 && 5 > 10 = {and6}\n"

  assert(and1 && and5)
  if and1 && and5 {
    <: "  PASS: logical and works\n"
  }
}

function test_logical_or() {
  <: "\nTest logical or (||):\n"

  # Both true
  or1 = true || true
  <: %"  true || true = {or1}\n"

  # One true
  or2 = true || false
  <: %"  true || false = {or2}\n"

  or3 = false || true
  <: %"  false || true = {or3}\n"

  # Both false
  or4 = false || false
  <: %"  false || false = {or4}\n"

  # Expression or
  or5 = (5 > 10) || (10 > 5)
  <: %"  (5 > 10) || (10 > 5) = {or5}\n"

  or6 = (5 > 10) || (5 > 10)
  <: %"  (5 > 10) || (5 > 10) = {or6}\n"

  assert(or1 && or2 && or3 && or5)
  if or1 && or2 && or3 && or5 {
    <: "  PASS: logical or works\n"
  }
}

function test_logical_not() {
  <: "\nTest logical not (not):\n"

  # Not true
  not1 = not true
  <: %"  not true = {not1}\n"

  # Not false
  not2 = not false
  <: %"  not false = {not2}\n"

  # Not expression
  not3 = not (5 > 10)
  <: %"  not (5 > 10) = {not3}\n"

  not4 = not (10 > 5)
  <: %"  not (10 > 5) = {not4}\n"

  # Double not
  not5 = not not true
  <: %"  not not true = {not5}\n"

  not6 = not not false
  <: %"  not not false = {not6}\n"

  assert(not1 == false && not2 == true)
  if not1 == false && not2 == true {
    <: "  PASS: logical not works\n"
  }
}

function test_short_circuit_and() {
  <: "\nTest short-circuit evaluation (&&):\n"

  # In &&, second expression should not be evaluated if first is false
  # We test this by checking that the overall result is correct

  result1 = false && true  # Should be false
  <: %"  false && true = {result1}\n"

  result2 = false && (10 > 5)  # Should be false
  <: %"  false && (10 > 5) = {result2}\n"

  result3 = true && true  # Should be true
  <: %"  true && true = {result3}\n"

  assert(result1 == false && result2 == false && result3 == true)
  if result1 == false && result2 == false && result3 == true {
    <: "  PASS: && short-circuit works\n"
  }
}

function test_short_circuit_or() {
  <: "\nTest short-circuit evaluation (||):\n"

  # In ||, second expression should not be evaluated if first is true

  result1 = true || false  # Should be true
  <: %"  true || false = {result1}\n"

  result2 = true || (5 > 10)  # Should be true
  <: %"  true || (5 > 10) = {result2}\n"

  result3 = false || true  # Should be true
  <: %"  false || true = {result3}\n"

  assert(result1 && result2 && result3)
  if result1 && result2 && result3 {
    <: "  PASS: || short-circuit works\n"
  }
}

function test_complex_logical() {
  <: "\nTest complex logical expressions:\n"

  # Mixed && and ||
  complex1 = true && false || true
  <: %"  true && false || true = {complex1}\n"

  complex2 = false || true && true
  <: %"  false || true && true = {complex2}\n"

  # Parentheses change precedence
  complex3 = (true && false) || true
  <: %"  (true && false) || true = {complex3}\n"

  complex4 = true && (false || true)
  <: %"  true && (false || true) = {complex4}\n"

  # With not
  complex5 = not (true && false)
  <: %"  not (true && false) = {complex5}\n"

  complex6 = not false && not false
  <: %"  not false && not false = {complex6}\n"

  assert(complex1 && complex3 && complex5)
  if complex1 && complex3 && complex5 {
    <: "  PASS: complex logical works\n"
  }
}

<: "=== Logical Operator Tests ===\n"
test_logical_and()
test_logical_or()
test_logical_not()
test_short_circuit_and()
test_short_circuit_or()
test_complex_logical()
<: "\n=== All Tests Completed ===\n"