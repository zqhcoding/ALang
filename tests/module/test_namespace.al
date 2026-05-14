#!al
# Test namespace access: module.symbol

function test_namespace_access() {
  <: "Test namespace access:\n"

  import module_test_a

  # Access via namespace
  <: f"  module_test_a.PI = {module_test_a.PI}\n"
  <: f"  module_test_a.add(1, 2) = {module_test_a.add(1, 2)}\n"

  <: "  PASS: namespace access\n"
}

function test_namespace_variable_access() {
  <: "\nTest namespace variable access:\n"

  import module_test_a
  import module_test_b

  <: f"  module_test_a.PI = {module_test_a.PI}\n"
  <: f"  module_test_b.E = {module_test_b.E}\n"

  <: "  PASS: namespace variable\n"
}

function test_namespace_function_access() {
  <: "\nTest namespace function access:\n"

  import module_test_a

  result1 = module_test_a.add(10, 20)
  result2 = module_test_a.multiply(5, 6)

  <: f"  add(10, 20) = {result1}\n"
  <: f"  multiply(5, 6) = {result2}\n"

  <: "  PASS: namespace function\n"
}

function test_namespace_in_expression() {
  <: "\nTest namespace in expression:\n"

  import module_test_a

  # Use in complex expression
  result = module_test_a.add(5, module_test_a.multiply(2, 3))
  <: f"  add(5, multiply(2,3)) = {result}\n"

  <: "  PASS: namespace in expression\n"
}

function test_namespace_in_condition() {
  <: "\nTest namespace in condition:\n"

  import module_test_a

  if module_test_a.PI > 3 {
    <: "  PI > 3 is true\n"
  }

  <: "  PASS: namespace in condition\n"
}

function test_namespace_nested() {
  <: "\nTest nested namespace calls:\n"

  import module_test_a

  result = module_test_a.add(module_test_a.PI, module_test_a.add(1, 2))
  <: f"  nested calls result = {result}\n"

  <: "  PASS: nested namespace\n"
}

function test_namespace_alias_comparison() {
  <: "\nTest namespace alias access:\n"

  import module_test_a as math

  <: f"  math.PI = {math.PI}\n"
  <: f"  math.add(3, 4) = {math.add(3, 4)}\n"

  <: "  PASS: namespace alias\n"
}

function test_namespace_chained() {
  <: "\nTest chained namespace access:\n"

  import module_test_a as a
  import module_test_b as b

  result = a.add(a.PI, b.E)
  <: f"  a.add(a.PI, b.E) = {result}\n"

  <: "  PASS: chained namespace\n"
}

<: "=== Namespace Access Tests ===\n"
test_namespace_access()
test_namespace_variable_access()
test_namespace_function_access()
test_namespace_in_expression()
test_namespace_in_condition()
test_namespace_nested()
test_namespace_alias_comparison()
test_namespace_chained()
<: "\n=== All Tests Completed ===\n"