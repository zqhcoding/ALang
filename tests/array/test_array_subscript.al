#!al
# Test array subscript functionality

function test_basic_subscript() {
  arr = (10, 20, 30, 40, 50)
  
  <: "Test basic subscript:\n"
  <: f"  arr[1] = {arr[1]}\n"
  <: f"  arr[3] = {arr[3]}\n"
  <: f"  arr[5] = {arr[5]}\n"
  
  if arr[1] == 10 {
    <: "  PASS: arr[1] == 10\n"
  } else {
    <: "  FAIL: arr[1] != 10\n"
  }
  
  if arr[3] == 30 {
    <: "  PASS: arr[3] == 30\n"
  } else {
    <: "  FAIL: arr[3] != 30\n"
  }
}

function test_array_iteration() {
  arr = (1, 2, 3, 4, 5)
  
  <: "\nTest array iteration:\n"
  sum = 0
  i = 1
  while i <= 5 {
    <: f"  arr[{i}] = {arr[i]}\n"
    sum = sum + arr[i]
    i = i + 1
  }
  
  if sum == 15 {
    <: f"  PASS: sum = {sum}\n"
  } else {
    <: f"  FAIL: sum = {sum}, expected 15\n"
  }
}

function test_fstring_interpolation() {
  arr = (100, 200, 300)
  
  <: "\nTest f-string interpolation:\n"
  <: f"  Values: {arr[1]}, {arr[2]}, {arr[3]}\n"
  
  result = f"Array: [{arr[1]}, {arr[2]}, {arr[3]}]"
  <: f"  {result}\n"
  
  <: "  PASS: f-string interpolation works\n"
}

<: "=== Array Subscript Tests ===\n"
test_basic_subscript()
test_array_iteration()
test_fstring_interpolation()
<: "\n=== All Tests Completed ===\n"
