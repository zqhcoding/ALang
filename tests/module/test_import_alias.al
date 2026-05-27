#!al
# Test import with alias: import module as alias

function test_import_as_alias() {
  <: "Test import as alias:\n"

  import module_test_a as mta

  <: %"  mta.PI = {mta.PI}\n"
  <: %"  mta.add(2, 3) = {mta.add(2, 3)}\n"

  <: "  PASS: import as alias\n"
}

function test_import_multiple_aliases() {
  <: "\nTest import multiple with aliases:\n"

  import module_test_a as a
  import module_test_b as b

  <: %"  a.PI = {a.PI}\n"
  <: %"  b.E = {b.E}\n"

  <: "  PASS: multiple aliases\n"
}

function test_alias_avoid_conflict() {
  <: "\nTest alias to avoid naming conflict:\n"

  # If both modules have same name symbol
  import module_test_a as mod1
  import module_test_b as mod2

  <: %"  mod1.PI = {mod1.PI}\n"
  <: %"  mod2.E = {mod2.E}\n"

  <: "  PASS: alias avoid conflict\n"
}

function test_alias_in_function() {
  <: "\nTest alias used in function:\n"

  import module_test_a as math

  function compute(x) {
    return math.multiply(x, math.PI)
  }

  result = compute(2)
  <: %"  compute(2) = {result}\n"

  <: "  PASS: alias in function\n"
}

function test_alias_chained() {
  <: "\nTest alias in chained access:\n"

  import module_test_a as m

  # Chain access through alias
  val1 = m.PI
  val2 = m.add(val1, 10)

  <: %"  m.PI + 10 = {val2}\n"

  <: "  PASS: alias chained\n"
}

function test_alias_vs_original() {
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

function test_short_alias() {
  <: "\nTest short alias:\n"

  import module_test_a as x

  <: %"  x.PI = {x.PI}\n"

  <: "  PASS: short alias\n"
}

<: "=== Import Alias Tests ===\n"
test_import_as_alias()
test_import_multiple_aliases()
test_alias_avoid_conflict()
test_alias_in_function()
test_alias_chained()
test_alias_vs_original()
test_short_alias()
<: "\n=== All Tests Completed ===\n"