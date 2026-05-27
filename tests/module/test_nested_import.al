#!al
# Test nested import: A imports B, C imports A

function test_nested_import_chain() {
  <: "Test nested import chain:\n"

  # module_test_b imports module_test_a
  import module_test_b

  <: %"  module_test_b.E = {module_test_b.E}\n"

  <: "  PASS: nested import chain\n"
}

function test_import_module_that_imports() {
  <: "\nTest import module with internal import:\n"

  import module_test_b

  # module_test_b should have access to module_test_a's exports
  <: %"  module_test_b.add_via_a(1, 2) = {module_test_b.add_via_a(1, 2)}\n"

  <: "  PASS: module with internal import\n"
}

function test_two_level_import() {
  <: "\nTest two-level import:\n"

  import module_test_a
  import module_test_b

  # Use both directly
  result = module_test_a.add(module_test_b.E, 10)
  <: %"  a.add(b.E, 10) = {result}\n"

  <: "  PASS: two-level import\n"
}

function test_import_with_dependencies() {
  <: "\nTest import with dependencies:\n"

  import module_test_b

  # module_test_b uses module_test_a internally
  <: %"  b.E = {module_test_b.E}\n"
  <: %"  b.combined = {module_test_b.combined}\n"

  <: "  PASS: import with dependencies\n"
}

function test_import_both_levels() {
  <: "\nTest import at both levels:\n"

  import module_test_a
  import module_test_b

  <: "  Access both modules:\n"
  <: %"    module_test_a.PI = {module_test_a.PI}\n"
  <: %"    module_test_b.E = {module_test_b.E}\n"

  <: "  PASS: both level import\n"
}

function test_import_order() {
  <: "\nTest import order independence:\n"

  # Import in reverse order
  import module_test_b
  import module_test_a

  <: %"  a.PI = {module_test_a.PI}\n"
  <: %"  b.E = {module_test_b.E}\n"

  <: "  PASS: import order\n"
}

<: "=== Nested Import Tests ===\n"
test_nested_import_chain()
test_import_module_that_imports()
test_two_level_import()
test_import_with_dependencies()
test_import_both_levels()
test_import_order()
<: "\n=== All Tests Completed ===\n"