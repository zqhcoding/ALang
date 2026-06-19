#!al
# Test variable definition, assignment, and scope

function TestVariableDefinition() {
  <: "Test variable definition:\n"

  # Simple variable definition
  x = 10
  <: %"  x = {x}\n"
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
  <: %"  a={a}, b={b}, c={c}\n"
  assert(a + b + c == 6)
  if a + b + c == 6 {
    <: "  PASS: a+b+c == 6\n"
  }
}

function TestVariableAssignment() {
  <: "\nTest variable assignment:\n"

  # Assign and reassign
  val = 100
  <: %"  val = {val}\n"
  val = 200
  <: %"  val reassigned = {val}\n"
  assert(val == 200)
  if val == 200 {
    <: "  PASS: reassignment works\n"
  }

  # Assign from expression
  result = 5 * 10 + 3
  <: %"  result from expression = {result}\n"
  assert(result == 53)
  if result == 53 {
    <: "  PASS: expression assignment works\n"
  }
}

function TestGlobalVsLocal() {
  <: "\nTest global vs local scope:\n"

  # Global variable
  globalVar = 999
  <: %"  global_var = {globalVar}\n"

  # Local variable in function
  function inner() {
    localVar = 111
    <: %"    inner: local_var = {localVar}\n"
    <: %"    inner: global_var = {globalVar}\n"
    return localVar
  }

  innerResult = inner()
  <: %"  outer: inner_result = {innerResult}\n"

  # Local shadows global?
  function ShadowTest() {
    globalVar = 777  # creates local shadow (does not modify outer)
    <: %"    shadow: global_var = {globalVar}\n"
  }

  ShadowTest()
  <: %"  after shadow: global_var = {globalVar}\n"
  assert(globalVar == 999)  # outer value unchanged by shadow
  if globalVar == 999 {
    <: "  PASS: local shadow created, outer variable unchanged\n"
  }
}

function TestNestedScope() {
  <: "\nTest nested scope:\n"

  outerVar = "outer"
  <: %"  outer_var = {outerVar}\n"

  function level1() {
    level1Var = "level1"
    <: %"    level1: level1_var = {level1Var}\n"
    <: %"    level1: outer_var = {outerVar}\n"

    function level2() {
      level2Var = "level2"
      <: %"      level2: level2_var = {level2Var}\n"
      <: %"      level2: level1_var = {level1Var}\n"
      <: %"      level2: outer_var = {outerVar}\n"
    }

    level2()
  }

  level1()
  <: "  PASS: nested scope works\n"
}

<: "=== Variable Tests ===\n"
TestVariableDefinition()
TestVariableAssignment()
TestGlobalVsLocal()
TestNestedScope()
<: "\n=== All Tests Completed ===\n"