#!al
# Test symbol import with alias: import module.symbol as name

function TestImportSymbolAsAlias() {
  <: "Test import symbol with alias:\n"

  import module_test_a.PI as PI_VALUE

  <: %"  PI_VALUE = {PI_VALUE}\n"

  <: "  PASS: symbol with alias\n"
}

function TestImportMultipleSymbolAliases() {
  <: "\nTest multiple symbols with aliases:\n"

  import module_test_a.PI as P
  import module_test_a.add as PLUS

  <: %"  P = {P}\n"
  <: %"  PLUS(3, 4) = {PLUS(3, 4)}\n"

  <: "  PASS: multiple symbol aliases\n"
}

function TestSymbolAliasAvoidConflict() {
  <: "\nTest symbol alias to avoid conflict:\n"

  # If symbol name conflicts with local variable
  PI = 100  # Local PI

  import module_test_a.PI as REAL_PI

  <: %"  local PI = {PI}\n"
  <: %"  imported REAL_PI = {REAL_PI}\n"

  <: "  PASS: alias avoid conflict\n"
}

function TestSymbolAliasShort() {
  <: "\nTest short symbol alias:\n"

  import module_test_a.add as a
  import module_test_a.multiply as m

  <: %"  a(1, 2) = {a(1, 2)}\n"
  <: %"  m(3, 4) = {m(3, 4)}\n"

  <: "  PASS: short symbol alias\n"
}

function TestSymbolAliasInExpression() {
  <: "\nTest symbol alias in expression:\n"

  import module_test_a.PI as pi
  import module_test_a.add as sum

  result = sum(pi, 100)
  <: %"  sum(pi, 100) = {result}\n"

  <: "  PASS: symbol alias in expression\n"
}

function TestSymbolAliasInFunction() {
  <: "\nTest symbol alias in function:\n"

  import module_test_a.add as plus

  function calculate(x, y) {
    return plus(x, y) * 2
  }

  <: %"  calculate(5, 3) = {calculate(5, 3)}\n"

  <: "  PASS: symbol alias in function\n"
}

function TestMixedImportStyles() {
  <: "\nTest mixed import styles:\n"

  # Full module import
  import module_test_a as mod

  # Symbol import with alias
  import module_test_a.PI as piVal

  <: %"  mod.PI = {mod.PI}\n"
  <: %"  pi_val = {piVal}\n"

  <: "  PASS: mixed import styles\n"
}

<: "=== Import Symbol Alias Tests ===\n"
TestImportSymbolAsAlias()
TestImportMultipleSymbolAliases()
TestSymbolAliasAvoidConflict()
TestSymbolAliasShort()
TestSymbolAliasInExpression()
TestSymbolAliasInFunction()
TestMixedImportStyles()
<: "\n=== All Tests Completed ===\n"