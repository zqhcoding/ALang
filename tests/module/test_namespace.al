#!al
# Test namespace access: module.symbol

function TestNamespaceAccess() {
  <: "Test namespace access:\n"

  import module_test_a

  # Access via namespace
  <: %"  module_test_a.PI = {module_test_a.PI}\n"
  <: %"  module_test_a.Add(1, 2) = {module_test_a.Add(1, 2)}\n"

  <: "  PASS: namespace access\n"
}

function TestNamespaceVariableAccess() {
  <: "\nTest namespace variable access:\n"

  import module_test_a
  import module_test_b

  <: %"  module_test_a.PI = {module_test_a.PI}\n"
  <: %"  module_test_b.E = {module_test_b.E}\n"

  <: "  PASS: namespace variable\n"
}

function TestNamespaceFunctionAccess() {
  <: "\nTest namespace function access:\n"

  import module_test_a

  result1 = module_test_a.Add(10, 20)
  result2 = module_test_a.Multiply(5, 6)

  <: %"  add(10, 20) = {result1}\n"
  <: %"  multiply(5, 6) = {result2}\n"

  <: "  PASS: namespace function\n"
}

function TestNamespaceInExpression() {
  <: "\nTest namespace in expression:\n"

  import module_test_a

  # Use in complex expression
  result = module_test_a.Add(5, module_test_a.Multiply(2, 3))
  <: %"  add(5, multiply(2,3)) = {result}\n"

  <: "  PASS: namespace in expression\n"
}

function TestNamespaceInCondition() {
  <: "\nTest namespace in condition:\n"

  import module_test_a

  if module_test_a.PI > 3 {
    <: "  PI > 3 is true\n"
  }

  <: "  PASS: namespace in condition\n"
}

function TestNamespaceNested() {
  <: "\nTest nested namespace calls:\n"

  import module_test_a

  result = module_test_a.Add(module_test_a.PI, module_test_a.Add(1, 2))
  <: %"  nested calls result = {result}\n"

  <: "  PASS: nested namespace\n"
}

function TestNamespaceAliasComparison() {
  <: "\nTest namespace alias access:\n"

  import module_test_a as math

  <: %"  math.PI = {math.PI}\n"
  <: %"  math.Add(3, 4) = {math.Add(3, 4)}\n"

  <: "  PASS: namespace alias\n"
}

function TestNamespaceChained() {
  <: "\nTest chained namespace access:\n"

  import module_test_a as a
  import module_test_b as b

  result = a.Add(a.PI, b.E)
  <: %"  a.Add(a.PI, b.E) = {result}\n"

  <: "  PASS: chained namespace\n"
}

<: "=== Namespace Access Tests ===\n"
TestNamespaceAccess()
TestNamespaceVariableAccess()
TestNamespaceFunctionAccess()
TestNamespaceInExpression()
TestNamespaceInCondition()
TestNamespaceNested()
TestNamespaceAliasComparison()
TestNamespaceChained()
<: "\n=== All Tests Completed ===\n"