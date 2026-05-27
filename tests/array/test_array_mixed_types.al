#!al
# Test arrays with mixed types: (int, float, string)

function test_int_float_mixed() {
  <: "Test int and float mixed:\n"

  arr = [1, 2.5, 3, 4.75]
  <: %"  mixed int/float = {arr}\n"

  <: %"  arr[0] = {arr[0]} (int)\n"
  <: %"  arr[1] = {arr[1]} (float)\n"

  # Operations on mixed
  sum = 0
  for x : arr {
    sum = sum + x
  }
  <: %"  sum = {sum}\n"

  <: "  PASS: int/float mixed\n"
}

function test_number_string_mixed() {
  <: "\nTest number and string mixed:\n"

  arr = [10, "hello", 20, "world"]
  <: %"  mixed number/str = {arr}\n"

  <: %"  arr[0] = {arr[0]}\n"
  <: %"  arr[1] = {arr[1]}\n"

  <: "  PASS: number/str mixed\n"
}

function test_all_types_mixed() {
  <: "\nTest all types mixed:\n"

  arr = [1, 2.5, "text", true, false]
  <: %"  all types = {arr}\n"

  <: %"  arr[0] = {arr[0]}\n"
  <: %"  arr[1] = {arr[1]}\n"
  <: %"  arr[2] = {arr[2]}\n"
  <: %"  arr[3] = {arr[3]}\n"
  <: %"  arr[4] = {arr[4]}\n"

  <: "  PASS: all types mixed\n"
}

function test_mixed_iteration() {
  <: "\nTest mixed iteration:\n"

  arr = [100, 3.14, "test"]

  for x : arr {
    <: %"  element: {x}\n"
  }

  <: "  PASS: mixed iteration\n"
}

function test_mixed_as_param() {
  <: "\nTest mixed as param:\n"

  function process_mixed(mix) {
    <: %"  received: {mix}\n"
    <: %"  len: {mix.len}\n"
    return mix.len
  }

  result = process_mixed([1, "two", 3.0])
  <: %"  result = {result}\n"

  assert(result == 3)
  if result == 3 {
    <: "  PASS: mixed as param\n"
  }
}

function test_mixed_with_bool() {
  <: "\nTest mixed with booleans:\n"

  arr = [true, false, 1, 0]
  <: %"  bool mixed = {arr}\n"

  <: %"  arr[0] = {arr[0]}\n"
  <: %"  arr[1] = {arr[1]}\n"

  <: "  PASS: mixed with bool\n"
}

function test_mixed_operations() {
  <: "\nTest operations on mixed:\n"

  # Only numeric operations
  nums = [10, 20.5, 30]
  sum = 0

  for n : nums {
    sum = sum + n
  }
  <: %"  sum of numeric = {sum}\n"

  assert(sum == 60.5)
  if sum == 60.5 {
    <: "  PASS: mixed numeric operations\n"
  }
}

function test_mixed_array_len() {
  <: "\nTest mixed array .len:\n"

  arr = [1, 2.5, "x", true, [1, 2]]
  <: %"  len = {arr.len}\n"

  assert(arr.len == 5)
  if arr.len == 5 {
    <: "  PASS: mixed array len\n"
  }
}

<: "=== Mixed Type Array Tests ===\n"
test_int_float_mixed()
test_number_string_mixed()
test_all_types_mixed()
test_mixed_iteration()
test_mixed_as_param()
test_mixed_with_bool()
test_mixed_operations()
test_mixed_array_len()
<: "\n=== All Tests Completed ===\n"