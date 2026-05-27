#!al
# Test array element assignment: arr[i] = x

function test_basic_element_assign() {
  <: "Test basic element assignment:\n"

  # Create array
  arr = [1, 2, 3, 4, 5]
  <: %"  initial arr = {arr}\n"

  # Assign to element
  arr[0] = 10
  <: %"  after arr[0] = 10: {arr}\n"

  arr[2] = 30
  <: %"  after arr[2] = 30: {arr}\n"

  assert(arr[0] == 10 && arr[2] == 30)
  if arr[0] == 10 && arr[2] == 30 {
    <: "  PASS: basic element assign\n"
  }
}

function test_assign_from_variable() {
  <: "\nTest assign from variable:\n"

  arr = [0, 0, 0]
  val = 100

  arr[1] = val
  <: %"  arr after val assign = {arr}\n"

  # Update variable and assign again
  val = 200
  arr[2] = val
  <: %"  arr after updated val = {arr}\n"

  assert(arr[1] == 100 && arr[2] == 200)
  if arr[1] == 100 && arr[2] == 200 {
    <: "  PASS: assign from variable\n"
  }
}

function test_assign_from_expression() {
  <: "\nTest assign from expression:\n"

  arr = [0, 0, 0]

  arr[0] = 5 + 5
  <: %"  arr[0] = 5+5 => {arr}\n"

  arr[1] = 10 * 3
  <: %"  arr[1] = 10*3 => {arr}\n"

  arr[2] = arr[0] + arr[1]
  <: %"  arr[2] = arr[0]+arr[1] => {arr}\n"

  assert(arr[0] == 10 && arr[1] == 30 && arr[2] == 40)
  if arr[0] == 10 && arr[1] == 30 && arr[2] == 40 {
    <: "  PASS: assign from expression\n"
  }
}

function test_assign_in_loop() {
  <: "\nTest assign in loop:\n"

  arr = [0, 0, 0, 0, 0]

  i = 0
  while i < 5 {
    arr[i] = i * i  # Square each index
    i = i + 1
  }

  <: %"  arr after loop = {arr}\n"

  assert(arr[0] == 0 && arr[2] == 4 && arr[4] == 16)
  if arr[0] == 0 && arr[2] == 4 && arr[4] == 16 {
    <: "  PASS: assign in loop\n"
  }
}

function test_assign_all_elements() {
  <: "\nTest assign all elements:\n"

  arr = [1, 2, 3]

  # Replace all elements
  arr[0] = 100
  arr[1] = 200
  arr[2] = 300

  <: %"  arr = {arr}\n"

  sum = 0
  for x : arr {
    sum = sum + x
  }

  assert(sum == 600)
  if sum == 600 {
    <: "  PASS: assign all elements\n"
  }
}

function test_assign_nested_index() {
  <: "\nTest nested index assignment:\n"

  arr = [10, 20, 30]
  idx = 1

  # Use variable as index
  arr[idx] = 50
  <: %"  arr after arr[idx] = 50: {arr}\n"

  # Expression as index
  arr[idx + 1] = 60
  <: %"  arr after arr[idx+1] = 60: {arr}\n"

  assert(arr[1] == 50 && arr[2] == 60)
  if arr[1] == 50 && arr[2] == 60 {
    <: "  PASS: nested index assign\n"
  }
}

function test_assign_with_swap() {
  <: "\nTest swap using assignment:\n"

  arr = [1, 2]

  <: %"  before swap: {arr}\n"

  # Swap elements
  temp = arr[0]
  arr[0] = arr[1]
  arr[1] = temp

  <: %"  after swap: {arr}\n"

  assert(arr[0] == 2 && arr[1] == 1)
  if arr[0] == 2 && arr[1] == 1 {
    <: "  PASS: swap via assignment\n"
  }
}

<: "=== Array Element Assignment Tests ===\n"
test_basic_element_assign()
test_assign_from_variable()
test_assign_from_expression()
test_assign_in_loop()
test_assign_all_elements()
test_assign_nested_index()
test_assign_with_swap()
<: "\n=== All Tests Completed ===\n"