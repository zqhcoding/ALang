#!al
# Test array creation syntax []

function test_basic_array() {
  <: "Test basic array creation:\n"

  # Integer array
  int_arr = [1, 2, 3, 4, 5]
  <: f"  int_arr = {int_arr}\n"
  <: f"  int_arr.len = {int_arr.len}\n"

  assert(int_arr.len == 5)
  if int_arr.len == 5 {
    <: "  PASS: basic integer array\n"
  }
}

function test_single_element() {
  <: "\nTest single element array:\n"

  # Single element list (use [] syntax)
  single = [42]
  <: f"  single = {single}\n"
  <: f"  single.len = {single.len}\n"

  assert(single.len == 1)
  if single.len == 1 {
    <: "  PASS: single element array\n"
  }
}

function test_large_array() {
  <: "\nTest large array:\n"

  # 20 elements
  large = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20]
  <: f"  large.len = {large.len}\n"

  # Sum verification
  sum = 0
  for x : large {
    sum = sum + x
  }
  <: f"  sum of large = {sum}\n"

  assert(sum == 210)
  if sum == 210 {
    <: "  PASS: large array\n"
  }
}

function test_variable_elements() {
  <: "\nTest array with variable elements:\n"

  a = 10
  b = 20
  c = 30

  # Variables as elements
  var_arr = [a, b, c, a + b]
  <: f"  var_arr = {var_arr}\n"
  <: f"  var_arr[3] = {var_arr[3]}\n"

  assert(var_arr[3] == 30)
  if var_arr[3] == 30 {
    <: "  PASS: variable elements\n"
  }
}

function test_expression_elements() {
  <: "\nTest array with expression elements:\n"

  # Expressions as elements
  expr_arr = [1 + 1, 2 * 2, 10 - 5, 100 / 10]
  <: f"  expr_arr = {expr_arr}\n"

  <: f"  expr_arr[0] = {expr_arr[0]}\n"
  <: f"  expr_arr[1] = {expr_arr[1]}\n"

  assert(expr_arr[0] == 2 && expr_arr[1] == 4)
  if expr_arr[0] == 2 && expr_arr[1] == 4 {
    <: "  PASS: expression elements\n"
  }
}

function test_array_from_function() {
  <: "\nTest array returned from function:\n"

  function make_array(n) {
    arr = [n, n * 2, n * 3]
    return arr
  }

  result_arr = make_array(5)
  <: f"  make_array(5) = {result_arr}\n"

  assert(result_arr[2] == 15)
  if result_arr[2] == 15 {
    <: "  PASS: array from function\n"
  }
}

function test_array_in_expression() {
  <: "\nTest array in expressions:\n"

  arr1 = [1, 2, 3]
  arr2 = [10, 20, 30]

  # Array indexing in expression
  val = arr1[0] + arr2[0]
  <: f"  arr1[0] + arr2[0] = {val}\n"

  assert(val == 11)
  if val == 11 {
    <: "  PASS: array in expression\n"
  }
}

function test_array_comparison() {
  <: "\nTest array element comparison:\n"

  arr = [5, 10, 15]

  assert(arr[0] < arr[1] && arr[1] < arr[2])
  if arr[0] < arr[1] && arr[1] < arr[2] {
    <: "  PASS: array element comparison\n"
  }
}

<: "=== Array Creation Tests ===\n"
test_basic_array()
test_single_element()
test_large_array()
test_variable_elements()
test_expression_elements()
test_array_from_function()
test_array_in_expression()
test_array_comparison()
<: "\n=== All Tests Completed ===\n"