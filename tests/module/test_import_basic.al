#!al
# Test basic import statement: import module

function TestImportModule() {
  <: "Test import module:\n"

  import module_test_a

  <: %"  module_test_a.PI = {module_test_a.PI}\n"
  <: %"  module_test_a.Add(3, 7) = {module_test_a.Add(3, 7)}\n"

  <: "  PASS: import module\n"
}

function TestImportMultipleModules() {
  <: "\nTest import multiple modules:\n"

  import module_test_a
  import module_test_b

  <: %"  module_test_a.PI = {module_test_a.PI}\n"
  <: %"  module_test_b.E = {module_test_b.E}\n"

  <: "  PASS: import multiple modules\n"
}

function TestImportInFunction() {
  <: "\nTest import in function scope:\n"

  function UseImport() {
    import module_test_a
    return module_test_a.Add(1, 2)
  }

  result = UseImport()
  <: %"  use_import() = {result}\n"

  <: "  PASS: import in function\n"
}

function TestImportNestedCall() {
  <: "\nTest import with nested function calls:\n"

  import module_test_a

  function process(x) {
    return module_test_a.Multiply(x, 10)
  }

  result = process(5)
  <: %"  process(5) = {result}\n"

  <: "  PASS: import nested call\n"
}

function TestImportMultipleTimes() {
  <: "\nTest multiple import statements:\n"

  # Import same module twice (should not cause issues)
  import module_test_a
  import module_test_a

  <: %"  module_test_a.PI = {module_test_a.PI}\n"

  <: "  PASS: multiple imports\n"
}

function TestImportAndOverride() {
  <: "\nTest import and use in different scopes:\n"

  import module_test_a

  function scope1() {
    <: %"    scope1: PI = {module_test_a.PI}\n"
  }

  function scope2() {
    <: %"    scope2: add = {module_test_a.Add(5, 5)}\n"
  }

  scope1()
  scope2()

  <: "  PASS: import in different scopes\n"
}

<: "=== Import Basic Tests ===\n"
TestImportModule()
TestImportMultipleModules()
TestImportInFunction()
TestImportNestedCall()
TestImportMultipleTimes()
TestImportAndOverride()
<: "\n=== All Tests Completed ===\n"