#!al
# Test symbol import: import module.symbol

function TestImportSingleSymbol() {
  <: "Test import single symbol:\n"

  import module_test_a.PI

  <: %"  PI = {PI}\n"

  <: "  PASS: import single symbol\n"
}

function TestImportMultipleSymbols() {
  <: "\nTest import multiple symbols:\n"

  import module_test_a.PI
  import module_test_a.Add

  <: %"  PI = {PI}\n"
  <: %"  Add(5, 10) = {Add(5, 10)}\n"

  <: "  PASS: import multiple symbols\n"
}

function TestImportSymbolDifferentModules() {
  <: "\nTest symbols from different modules:\n"

  import module_test_a.PI
  import module_test_b.E

  <: %"  PI = {PI}\n"
  <: %"  E = {E}\n"

  <: "  PASS: symbols from different modules\n"
}

function TestImportSymbolInExpression() {
  <: "\nTest imported symbol in expression:\n"

  import module_test_a.PI
  import module_test_a.Add

  result = Add(PI, 10)
  <: %"  Add(PI, 10) = {result}\n"

  <: "  PASS: symbol in expression\n"
}

function TestImportSymbolInFunction() {
  <: "\nTest imported symbol in function:\n"

  import module_test_a.PI

  function UsePi(radius) {
    return 2 * PI * radius
  }

  <: %"  use_pi(5) = {UsePi(5)}\n"

  <: "  PASS: symbol in function\n"
}

function TestImportSymbolLoop() {
  <: "\nTest imported symbol in loop:\n"

  import module_test_a.Add

  arr = [1, 2, 3, 4, 5]
  sum = 0
  for x : arr {
    sum = Add(sum, x)
  }

  <: %"  sum = {sum}\n"

  <: "  PASS: symbol in loop\n"
}

function TestImportSymbolVsNamespace() {
  <: "\nTest symbol import vs namespace access:\n"

  # Direct symbol import
  import module_test_a.PI

  # Namespace import
  import module_test_a

  <: %"  imported PI = {PI}\n"
  <: %"  namespace PI = {module_test_a.PI}\n"

  assert(PI == module_test_a.PI)
  if PI == module_test_a.PI {
    <: "  PASS: symbol vs namespace\n"
  }
}

<: "=== Import Symbol Tests ===\n"
TestImportSingleSymbol()
TestImportMultipleSymbols()
TestImportSymbolDifferentModules()
TestImportSymbolInExpression()
TestImportSymbolInFunction()
TestImportSymbolLoop()
TestImportSymbolVsNamespace()
<: "\n=== All Tests Completed ===\n"