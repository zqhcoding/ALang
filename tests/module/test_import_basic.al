#!al
# Test basic import statement: import module

function test_import_module() {
  <: "Test import module:\n"

  import module_test_a

  <: f"  module_test_a.PI = {module_test_a.PI}\n"
  <: f"  module_test_a.add(3, 7) = {module_test_a.add(3, 7)}\n"

  <: "  PASS: import module\n"
}

function test_import_multiple_modules() {
  <: "\nTest import multiple modules:\n"

  import module_test_a
  import module_test_b

  <: f"  module_test_a.PI = {module_test_a.PI}\n"
  <: f"  module_test_b.E = {module_test_b.E}\n"

  <: "  PASS: import multiple modules\n"
}

function test_import_in_function() {
  <: "\nTest import in function scope:\n"

  function use_import() {
    import module_test_a
    return module_test_a.add(1, 2)
  }

  result = use_import()
  <: f"  use_import() = {result}\n"

  <: "  PASS: import in function\n"
}

function test_import_nested_call() {
  <: "\nTest import with nested function calls:\n"

  import module_test_a

  function process(x) {
    return module_test_a.multiply(x, 10)
  }

  result = process(5)
  <: f"  process(5) = {result}\n"

  <: "  PASS: import nested call\n"
}

function test_import_multiple_times() {
  <: "\nTest multiple import statements:\n"

  # Import same module twice (should not cause issues)
  import module_test_a
  import module_test_a

  <: f"  module_test_a.PI = {module_test_a.PI}\n"

  <: "  PASS: multiple imports\n"
}

function test_import_and_override() {
  <: "\nTest import and use in different scopes:\n"

  import module_test_a

  function scope1() {
    <: f"    scope1: PI = {module_test_a.PI}\n"
  }

  function scope2() {
    <: f"    scope2: add = {module_test_a.add(5, 5)}\n"
  }

  scope1()
  scope2()

  <: "  PASS: import in different scopes\n"
}

<: "=== Import Basic Tests ===\n"
test_import_module()
test_import_multiple_modules()
test_import_in_function()
test_import_nested_call()
test_import_multiple_times()
test_import_and_override()
<: "\n=== All Tests Completed ===\n"