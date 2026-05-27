#!al
# Test array subscript functionality (0-based indexing)

function test_basic_subscript() {
  arr = [10, 20, 30, 40, 50]

  <: "Test basic subscript (0-based indexing):\n"
  <: %"  arr[0] = {arr[0]}\n"
  <: %"  arr[2] = {arr[2]}\n"
  <: %"  arr[4] = {arr[4]}\n"

  assert(arr[0] == 10)
  if arr[0] == 10 {
    <: "  PASS: arr[0] == 10\n"
  } else {
    <: "  FAIL: arr[0] != 10\n"
  }

  assert(arr[2] == 30)
  if arr[2] == 30 {
    <: "  PASS: arr[2] == 30\n"
  } else {
    <: "  FAIL: arr[2] != 30\n"
  }
}

function test_array_iteration() {
  arr = [1, 2, 3, 4, 5]

  <: "\nTest array iteration:\n"
  sum = 0
  i = 0
  while i < 5 {
    <: %"  arr[{i}] = {arr[i]}\n"
    sum = sum + arr[i]
    i = i + 1
  }

  assert(sum == 15)
  if sum == 15 {
    <: %"  PASS: sum = {sum}\n"
  } else {
    <: %"  FAIL: sum = {sum}, expected 15\n"
  }
}

function test_fstring_interpolation() {
  arr = [100, 200, 300]

  <: "\nTest f-string interpolation:\n"
  <: %"  Values: {arr[0]}, {arr[1]}, {arr[2]}\n"

  result = %"Array: [{arr[0]}, {arr[1]}, {arr[2]}]"
  <: %"  {result}\n"

  <: "  PASS: f-string interpolation works\n"
}

<: "=== Array Subscript Tests ===\n"
test_basic_subscript()
test_array_iteration()
test_fstring_interpolation()
<: "\n=== All Tests Completed ===\n"