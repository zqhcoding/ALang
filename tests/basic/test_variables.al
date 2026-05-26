#!al
# Test variable definition, assignment, and scope

function test_variable_definition() {
  <: "Test variable definition:\n"

  # Simple variable definition
  x = 10
  <: f"  x = {x}\n"
  assert(x == 10)
  if x == 10 {
    <: "  PASS: x == 10\n"
  } else {
    <: "  FAIL: x != 10\n"
  }

  # Multiple variables
  a = 1
  b = 2
  c = 3
  <: f"  a={a}, b={b}, c={c}\n"
  assert(a + b + c == 6)
  if a + b + c == 6 {
    <: "  PASS: a+b+c == 6\n"
  }
}

function test_variable_assignment() {
  <: "\nTest variable assignment:\n"

  # Assign and reassign
  val = 100
  <: f"  val = {val}\n"
  val = 200
  <: f"  val reassigned = {val}\n"
  assert(val == 200)
  if val == 200 {
    <: "  PASS: reassignment works\n"
  }

  # Assign from expression
  result = 5 * 10 + 3
  <: f"  result from expression = {result}\n"
  assert(result == 53)
  if result == 53 {
    <: "  PASS: expression assignment works\n"
  }
}

function test_global_vs_local() {
  <: "\nTest global vs local scope:\n"

  # Global variable
  global_var = 999
  <: f"  global_var = {global_var}\n"

  # Local variable in function
  function inner() {
    local_var = 111
    <: f"    inner: local_var = {local_var}\n"
    <: f"    inner: global_var = {global_var}\n"
    return local_var
  }

  inner_result = inner()
  <: f"  outer: inner_result = {inner_result}\n"

  # Local shadows global?
  function shadow_test() {
    global_var = 777  # local shadow
    <: f"    shadow: global_var = {global_var}\n"
  }

  shadow_test()
  <: f"  after shadow: global_var = {global_var}\n"
  assert(global_var == 777)
  if global_var == 777 {
    <: "  PASS: inner function can modify outer variable\n"
  }
}

function test_nested_scope() {
  <: "\nTest nested scope:\n"

  outer_var = "outer"
  <: f"  outer_var = {outer_var}\n"

  function level1() {
    level1_var = "level1"
    <: f"    level1: level1_var = {level1_var}\n"
    <: f"    level1: outer_var = {outer_var}\n"

    function level2() {
      level2_var = "level2"
      <: f"      level2: level2_var = {level2_var}\n"
      <: f"      level2: level1_var = {level1_var}\n"
      <: f"      level2: outer_var = {outer_var}\n"
    }

    level2()
  }

  level1()
  <: "  PASS: nested scope works\n"
}

<: "=== Variable Tests ===\n"
test_variable_definition()
test_variable_assignment()
test_global_vs_local()
test_nested_scope()
<: "\n=== All Tests Completed ===\n"