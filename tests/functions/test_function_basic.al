#!al
# Test basic function definition and calling

function test_simple_function() {
  <: "Test simple function definition:\n"

  # Define and call no-param function
  function greet() {
    <: "    Hello from greet!\n"
  }

  greet()
  <: "  PASS: simple function called\n"
}

function test_single_param() {
  <: "\nTest single parameter function:\n"

  function square(x) {
    return x * x
  }

  sq = square(5)
  <: %"  square(5) = {sq}\n"

  sq2 = square(10)
  <: %"  square(10) = {sq2}\n"

  assert(sq == 25 && sq2 == 100)
  if sq == 25 && sq2 == 100 {
    <: "  PASS: single param function\n"
  }
}

function test_multiple_params() {
  <: "\nTest multiple parameter function:\n"

  function add3(a, b, c) {
    return a + b + c
  }

  sum = add3(1, 2, 3)
  <: %"  add3(1, 2, 3) = {sum}\n"

  sum2 = add3(10, 20, 30)
  <: %"  add3(10, 20, 30) = {sum2}\n"

  assert(sum == 6 && sum2 == 60)
  if sum == 6 && sum2 == 60 {
    <: "  PASS: multiple params function\n"
  }
}

function test_function_in_expression() {
  <: "\nTest function call in expression:\n"

  function double(x) {
    return x * 2
  }

  result1 = double(5) + 10
  <: %"  double(5) + 10 = {result1}\n"

  result2 = double(5) * double(3)
  <: %"  double(5) * double(3) = {result2}\n"

  result3 = 100 - double(20)
  <: %"  100 - double(20) = {result3}\n"

  assert(result1 == 20 && result2 == 60 && result3 == 60)
  if result1 == 20 && result2 == 60 && result3 == 60 {
    <: "  PASS: function in expression\n"
  }
}

function test_function_calling_other() {
  <: "\nTest function calling other function:\n"

  function add(a, b) {
    return a + b
  }

  function triple_add(x) {
    return add(x, add(x, x))
  }

  tri = triple_add(10)
  <: %"  triple_add(10) = {tri}\n"

  assert(tri == 30)
  if tri == 30 {
    <: "  PASS: function calling other\n"
  }
}

function test_void_function() {
  <: "\nTest void function (no return):\n"

  function print_msg(msg) {
    <: msg
    <: "\n"
  }

  print_msg("  message 1")
  print_msg("  message 2")

  <: "  PASS: void function called\n"
}

function test_nested_call() {
  <: "\nTest nested function calls:\n"

  function f1(x) {
    return x + 1
  }

  function f2(x) {
    return f1(x) * 2
  }

  function f3(x) {
    return f2(f1(x))
  }

  r1 = f1(10)
  <: %"  f1(10) = {r1}\n"

  r2 = f2(10)
  <: %"  f2(10) = {r2}\n"

  r3 = f3(10)
  <: %"  f3(10) = {r3}\n"

  # f3(10) = f2(f1(10)) = f2(11) = f1(11)*2 = 12*2 = 24
  assert(r1 == 11 && r2 == 22 && r3 == 24)
  if r1 == 11 && r2 == 22 && r3 == 24 {
    <: "  PASS: nested calls\n"
  }
}

function test_recursive_call() {
  <: "\nTest recursive function:\n"

  function countdown(n) {
    <: %"    countdown: {n}\n"
    if n <= 0 {
      <: "    done!\n"
      return
    }
    countdown(n - 1)
  }

  countdown(5)

  <: "  PASS: recursive function\n"
}

<: "=== Basic Function Tests ===\n"
test_simple_function()
test_single_param()
test_multiple_params()
test_function_in_expression()
test_function_calling_other()
test_void_function()
test_nested_call()
test_recursive_call()
<: "\n=== All Tests Completed ===\n"