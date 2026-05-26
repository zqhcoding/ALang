#!al
# Test symbol import: import module.symbol

function test_import_single_symbol() {
  <: "Test import single symbol:\n"

  import module_test_a.PI

  <: f"  PI = {PI}\n"

  <: "  PASS: import single symbol\n"
}

function test_import_multiple_symbols() {
  <: "\nTest import multiple symbols:\n"

  import module_test_a.PI
  import module_test_a.add

  <: f"  PI = {PI}\n"
  <: f"  add(5, 10) = {add(5, 10)}\n"

  <: "  PASS: import multiple symbols\n"
}

function test_import_symbol_different_modules() {
  <: "\nTest symbols from different modules:\n"

  import module_test_a.PI
  import module_test_b.E

  <: f"  PI = {PI}\n"
  <: f"  E = {E}\n"

  <: "  PASS: symbols from different modules\n"
}

function test_import_symbol_in_expression() {
  <: "\nTest imported symbol in expression:\n"

  import module_test_a.PI
  import module_test_a.add

  result = add(PI, 10)
  <: f"  add(PI, 10) = {result}\n"

  <: "  PASS: symbol in expression\n"
}

function test_import_symbol_in_function() {
  <: "\nTest imported symbol in function:\n"

  import module_test_a.PI

  function use_pi(radius) {
    return 2 * PI * radius
  }

  <: f"  use_pi(5) = {use_pi(5)}\n"

  <: "  PASS: symbol in function\n"
}

function test_import_symbol_loop() {
  <: "\nTest imported symbol in loop:\n"

  import module_test_a.add

  arr = [1, 2, 3, 4, 5]
  sum = 0
  for x : arr {
    sum = add(sum, x)
  }

  <: f"  sum = {sum}\n"

  <: "  PASS: symbol in loop\n"
}

function test_import_symbol_vs_namespace() {
  <: "\nTest symbol import vs namespace access:\n"

  # Direct symbol import
  import module_test_a.PI

  # Namespace import
  import module_test_a

  <: f"  imported PI = {PI}\n"
  <: f"  namespace PI = {module_test_a.PI}\n"

  assert(PI == module_test_a.PI)
  if PI == module_test_a.PI {
    <: "  PASS: symbol vs namespace\n"
  }
}

<: "=== Import Symbol Tests ===\n"
test_import_single_symbol()
test_import_multiple_symbols()
test_import_symbol_different_modules()
test_import_symbol_in_expression()
test_import_symbol_in_function()
test_import_symbol_loop()
test_import_symbol_vs_namespace()
<: "\n=== All Tests Completed ===\n"