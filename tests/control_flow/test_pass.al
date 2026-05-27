#!al
# Test pass statement (no-op)

function test_pass_empty_body() {
  <: "Test pass as empty body:\n"

  # Pass in if
  x = 10
  if x > 5 {
    pass
  }
  <: "  PASS: pass in if body\n"

  # Pass in else
  if x < 5 {
    <: "  FAIL: should not execute\n"
  } else {
    pass
  }
  <: "  PASS: pass in else body\n"
}

function test_pass_in_while() {
  <: "\nTest pass in while:\n"

  # Empty loop body with pass
  count = 0
  while count < 5 {
    count = count + 1
    pass  # Explicit pass after increment
  }
  <: %"  count={count}\n"

  assert(count == 5)
  if count == 5 {
    <: "  PASS: pass in while\n"
  }
}

function test_pass_in_for() {
  <: "\nTest pass in for:\n"

  # Empty for body
  arr = [1, 2, 3]
  for x : arr {
    pass
  }
  <: "  PASS: pass in for body\n"

  # Pass with conditional
  for x : arr {
    if x == 2 {
      pass  # Do nothing for x=2
    } else {
      <: %"  processed x={x}\n"
    }
  }
  <: "  PASS: conditional pass in for\n"
}

function test_pass_in_function() {
  <: "\nTest pass in function:\n"

  # Empty function body
  function empty_func() {
    pass
  }

  empty_func()
  <: "  PASS: pass in function body\n"

  # Function with only pass
  function pass_only() {
    pass
    pass
    pass
  }

  pass_only()
  <: "  PASS: multiple pass statements\n"
}

function test_pass_in_class() {
  <: "\nTest pass in class:\n"

  # Empty class body
  class EmptyClass {
    pass
  }

  <: "  PASS: pass in class body\n"

  # Method with pass
  class WithPassMethod {
    function doNothing() {
      pass
    }
  }

  obj = WithPassMethod()
  obj.doNothing()
  <: "  PASS: method with pass\n"
}

function test_pass_placeholder() {
  <: "\nTest pass as placeholder:\n"

  # Placeholder for future implementation
  function placeholder() {
    pass  # TODO: implement later
  }

  placeholder()
  <: "  PASS: pass as placeholder\n"

  # Conditional placeholder
  feature_enabled = false
  if feature_enabled {
    # Would have real implementation
    <: "  feature enabled\n"
  } else {
    pass  # Placeholder for disabled feature
  }
  <: "  PASS: conditional placeholder pass\n"
}

function test_pass_after_statement() {
  <: "\nTest pass after other statements:\n"

  # Pass after valid code
  x = 10
  <: %"  x={x}\n"
  pass
  <: "  PASS: pass after statement\n"

  # Multiple statements then pass
  a = 1
  b = 2
  c = a + b
  <: %"  c={c}\n"
  pass
  <: "  PASS: pass after multiple statements\n"
}

<: "=== Pass Statement Tests ===\n"
test_pass_empty_body()
test_pass_in_while()
test_pass_in_for()
test_pass_in_function()
test_pass_in_class()
test_pass_placeholder()
test_pass_after_statement()
<: "\n=== All Tests Completed ===\n"