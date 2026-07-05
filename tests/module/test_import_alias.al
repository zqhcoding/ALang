#!al
# Test import with alias: import module as alias

function TestImportAsAlias() {
  <: "Test import as alias:\n"

  import module_test_a as mta

  <: %"  mta.PI = {mta.PI}\n"
  <: %"  mta.Add(2, 3) = {mta.Add(2, 3)}\n"

  <: "  PASS: import as alias\n"
}

function TestImportMultipleAliases() {
  <: "\nTest import multiple with aliases:\n"

  import module_test_a as a
  import module_test_b as b

  <: %"  a.PI = {a.PI}\n"
  <: %"  b.E = {b.E}\n"

  <: "  PASS: multiple aliases\n"
}

function TestAliasAvoidConflict() {
  <: "\nTest alias to avoid naming conflict:\n"

  # If both modules have same name symbol
  import module_test_a as mod1
  import module_test_b as mod2

  <: %"  mod1.PI = {mod1.PI}\n"
  <: %"  mod2.E = {mod2.E}\n"

  <: "  PASS: alias avoid conflict\n"
}

function TestAliasInFunction() {
  <: "\nTest alias used in function:\n"

  import module_test_a as math

  function compute(x) {
    return math.Multiply(x, math.PI)
  }

  result = compute(2)
  <: %"  compute(2) = {result}\n"

  <: "  PASS: alias in function\n"
}

function TestAliasChained() {
  <: "\nTest alias in chained access:\n"

  import module_test_a as m

  # Chain access through alias
  val1 = m.PI
  val2 = m.Add(val1, 10)

  <: %"  m.PI + 10 = {val2}\n"

  <: "  PASS: alias chained\n"
}

function TestAliasVsOriginal() {
  <: "\nTest alias vs original name:\n"

  # Import with alias and without
  import module_test_a as alias
  import module_test_a

  <: %"  alias.PI = {alias.PI}\n"
  <: %"  module_test_a.PI = {module_test_a.PI}\n"

  assert(alias.PI == module_test_a.PI)
  if alias.PI == module_test_a.PI {
    <: "  PASS: alias equals original\n"
  }
}

function TestShortAlias() {
  <: "\nTest short alias:\n"

  import module_test_a as x

  <: %"  x.PI = {x.PI}\n"

  <: "  PASS: short alias\n"
}

<: "=== Import Alias Tests ===\n"
TestImportAsAlias()
TestImportMultipleAliases()
TestAliasAvoidConflict()
TestAliasInFunction()
TestAliasChained()
TestAliasVsOriginal()
TestShortAlias()
<: "\n=== All Tests Completed ===\n"