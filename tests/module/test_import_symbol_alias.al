#!al
# Test symbol import with alias: import module.symbol as name

function test_import_symbol_as_alias() {
  <: "Test import symbol with alias:\n"

  import module_test_a.PI as PI_VALUE

  <: f"  PI_VALUE = {PI_VALUE}\n"

  <: "  PASS: symbol with alias\n"
}

function test_import_multiple_symbol_aliases() {
  <: "\nTest multiple symbols with aliases:\n"

  import module_test_a.PI as P
  import module_test_a.add as PLUS

  <: f"  P = {P}\n"
  <: f"  PLUS(3, 4) = {PLUS(3, 4)}\n"

  <: "  PASS: multiple symbol aliases\n"
}

function test_symbol_alias_avoid_conflict() {
  <: "\nTest symbol alias to avoid conflict:\n"

  # If symbol name conflicts with local variable
  PI = 100  # Local PI

  import module_test_a.PI as REAL_PI

  <: f"  local PI = {PI}\n"
  <: f"  imported REAL_PI = {REAL_PI}\n"

  <: "  PASS: alias avoid conflict\n"
}

function test_symbol_alias_short() {
  <: "\nTest short symbol alias:\n"

  import module_test_a.add as a
  import module_test_a.multiply as m

  <: f"  a(1, 2) = {a(1, 2)}\n"
  <: f"  m(3, 4) = {m(3, 4)}\n"

  <: "  PASS: short symbol alias\n"
}

function test_symbol_alias_in_expression() {
  <: "\nTest symbol alias in expression:\n"

  import module_test_a.PI as pi
  import module_test_a.add as sum

  result = sum(pi, 100)
  <: f"  sum(pi, 100) = {result}\n"

  <: "  PASS: symbol alias in expression\n"
}

function test_symbol_alias_in_function() {
  <: "\nTest symbol alias in function:\n"

  import module_test_a.add as plus

  function calculate(x, y) {
    return plus(x, y) * 2
  }

  <: f"  calculate(5, 3) = {calculate(5, 3)}\n"

  <: "  PASS: symbol alias in function\n"
}

function test_mixed_import_styles() {
  <: "\nTest mixed import styles:\n"

  # Full module import
  import module_test_a as mod

  # Symbol import with alias
  import module_test_a.PI as pi_val

  <: f"  mod.PI = {mod.PI}\n"
  <: f"  pi_val = {pi_val}\n"

  <: "  PASS: mixed import styles\n"
}

<: "=== Import Symbol Alias Tests ===\n"
test_import_symbol_as_alias()
test_import_multiple_symbol_aliases()
test_symbol_alias_avoid_conflict()
test_symbol_alias_short()
test_symbol_alias_in_expression()
test_symbol_alias_in_function()
test_mixed_import_styles()
<: "\n=== All Tests Completed ===\n"