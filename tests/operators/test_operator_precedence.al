#!al
# Test operator precedence

function test_arithmetic_precedence() {
  <: "Test arithmetic precedence:\n"

  # * and / have higher precedence than + and -
  prec1 = 10 + 5 * 2
  <: %"  10 + 5 * 2 = {prec1} (expected 20, not 30)\n"

  prec2 = 10 - 5 * 2
  <: %"  10 - 5 * 2 = {prec2} (expected 0, not 10)\n"

  prec3 = 10 + 20 / 5
  <: %"  10 + 20 / 5 = {prec3} (expected 14, not 6)\n"

  prec4 = 100 - 50 / 10
  <: %"  100 - 50 / 10 = {prec4} (expected 95, not 5)\n"

  # Left-to-right for same precedence
  prec5 = 10 - 5 + 3
  <: %"  10 - 5 + 3 = {prec5} (expected 8, left-to-right)\n"

  prec6 = 100 / 10 * 5
  <: %"  100 / 10 * 5 = {prec6} (expected 50, left-to-right)\n"

  assert(prec1 == 20 && prec2 == 0 && prec3 == 14)
  if prec1 == 20 && prec2 == 0 && prec3 == 14 {
    <: "  PASS: arithmetic precedence works\n"
  }
}

function test_comparison_precedence() {
  <: "\nTest comparison precedence:\n"

  # Comparison lower than arithmetic
  cmp1 = 5 + 5 > 8
  <: %"  5 + 5 > 8 = {cmp1} (10 > 8 = true)\n"

  cmp2 = 10 - 2 < 5
  <: %"  10 - 2 < 5 = {cmp2} (8 < 5 = false)\n"

  cmp3 = 3 * 3 == 9
  <: %"  3 * 3 == 9 = {cmp3} (9 == 9 = true)\n"

  assert(cmp1 && cmp3)
  if cmp1 && cmp3 {
    <: "  PASS: comparison precedence works\n"
  }
}

function test_logical_precedence() {
  <: "\nTest logical precedence:\n"

  # && has higher precedence than ||
  log1 = true || false && false
  <: %"  true || false && false = {log1} (expected true, || after &&)\n"

  log2 = false && false || true
  <: %"  false && false || true = {log2} (expected true, || after &&)\n"

  log3 = true && true || false && false
  <: %"  true && true || false && false = {log3}\n"

  # not has highest precedence
  log4 = not false && true
  <: %"  not false && true = {log4} (true && true = true)\n"

  log5 = not true || false
  <: %"  not true || false = {log5} (false || false = false)\n"

  assert(log1 && log2 && log4)
  if log1 && log2 && log4 {
    <: "  PASS: logical precedence works\n"
  }
}

function test_parentheses_override() {
  <: "\nTest parentheses override precedence:\n"

  # Override arithmetic
  paren1 = (10 + 5) * 2
  <: %"  (10 + 5) * 2 = {paren1} (expected 30, override)\n"

  paren2 = (10 - 5) * 2
  <: %"  (10 - 5) * 2 = {paren2} (expected 10, override)\n"

  paren3 = 10 + (5 * 2)
  <: %"  10 + (5 * 2) = {paren3} (expected 20, same as default)\n"

  # Override logical
  paren4 = (true || false) && false
  <: %"  (true || false) && false = {paren4} (expected false, override)\n"

  paren5 = true && (false || true)
  <: %"  true && (false || true) = {paren5} (expected true, override)\n"

  # Nested parentheses
  paren6 = ((10 + 5) * 2) - 5
  <: %"  ((10 + 5) * 2) - 5 = {paren6} (expected 25)\n"

  assert(paren1 == 30 && paren2 == 10 && paren4 == false)
  if paren1 == 30 && paren2 == 10 && paren4 == false {
    <: "  PASS: parentheses override works\n"
  }
}

function test_mixed_precedence() {
  <: "\nTest mixed operator precedence:\n"

  # Arithmetic + comparison + logical
  mix1 = 5 > 3 && 10 > 5
  <: %"  5 > 3 && 10 > 5 = {mix1}\n"

  mix2 = 5 + 5 > 8 && 3 * 2 < 10
  <: %"  5 + 5 > 8 && 3 * 2 < 10 = {mix2}\n"

  mix3 = 10 < 5 || 5 + 5 == 10
  <: %"  10 < 5 || 5 + 5 == 10 = {mix3}\n"

  # Complex expression
  complex = 2 + 3 * 4 > 10 && 5 - 1 < 10 || false
  <: %"  2 + 3 * 4 > 10 && 5 - 1 < 10 || false = {complex}\n"

  assert(mix1 && mix2 && mix3)
  if mix1 && mix2 && mix3 {
    <: "  PASS: mixed precedence works\n"
  }
}

<: "=== Operator Precedence Tests ===\n"
test_arithmetic_precedence()
test_comparison_precedence()
test_logical_precedence()
test_parentheses_override()
test_mixed_precedence()
<: "\n=== All Tests Completed ===\n"