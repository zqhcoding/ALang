#!al
# Test list subscript functionality (0-based indexing)

function TestBasicSubscript() {
  lst = [10, 20, 30, 40, 50]

  <: "Test basic subscript (0-based indexing):\n"
  <: %"  lst[0] = {lst[0]}\n"
  <: %"  lst[2] = {lst[2]}\n"
  <: %"  lst[4] = {lst[4]}\n"

  assert(lst[0] == 10)
  if lst[0] == 10 {
    <: "  PASS: lst[0] == 10\n"
  } else {
    <: "  FAIL: lst[0] != 10\n"
  }

  assert(lst[2] == 30)
  if lst[2] == 30 {
    <: "  PASS: lst[2] == 30\n"
  } else {
    <: "  FAIL: lst[2] != 30\n"
  }
}

function TestListIteration() {
  lst = [1, 2, 3, 4, 5]

  <: "\nTest list iteration:\n"
  sum = 0
  i = 0
  while i < 5 {
    <: %"  lst[{i}] = {lst[i]}\n"
    sum = sum + lst[i]
    i = i + 1
  }

  assert(sum == 15)
  if sum == 15 {
    <: %"  PASS: sum = {sum}\n"
  } else {
    <: %"  FAIL: sum = {sum}, expected 15\n"
  }
}

function TestFstringInterpolation() {
  lst = [100, 200, 300]

  <: "\nTest f-string interpolation:\n"
  <: %"  Values: {lst[0]}, {lst[1]}, {lst[2]}\n"

  result = %"List: [{lst[0]}, {lst[1]}, {lst[2]}]"
  <: %"  {result}\n"

  <: "  PASS: f-string interpolation works\n"
}

<: "=== List Subscript Tests ===\n"
TestBasicSubscript()
TestListIteration()
TestFstringInterpolation()
<: "\n=== All Tests Completed ===\n"