#!al
# Test list element assignment: lst[i] = x

function TestBasicElementAssign() {
  <: "Test basic element assignment:\n"

  # Create list
  lst = [1, 2, 3, 4, 5]
  <: %"  initial lst = {lst}\n"

  # Assign to element
  lst[0] = 10
  <: %"  after lst[0] = 10: {lst}\n"

  lst[2] = 30
  <: %"  after lst[2] = 30: {lst}\n"

  assert(lst[0] == 10 && lst[2] == 30)
  if lst[0] == 10 && lst[2] == 30 {
    <: "  PASS: basic element assign\n"
  }
}

function TestAssignFromVariable() {
  <: "\nTest assign from variable:\n"

  lst = [0, 0, 0]
  val = 100

  lst[1] = val
  <: %"  lst after val assign = {lst}\n"

  # Update variable and assign again
  val = 200
  lst[2] = val
  <: %"  lst after updated val = {lst}\n"

  assert(lst[1] == 100 && lst[2] == 200)
  if lst[1] == 100 && lst[2] == 200 {
    <: "  PASS: assign from variable\n"
  }
}

function TestAssignFromExpression() {
  <: "\nTest assign from expression:\n"

  lst = [0, 0, 0]

  lst[0] = 5 + 5
  <: %"  lst[0] = 5+5 => {lst}\n"

  lst[1] = 10 * 3
  <: %"  lst[1] = 10*3 => {lst}\n"

  lst[2] = lst[0] + lst[1]
  <: %"  lst[2] = lst[0]+lst[1] => {lst}\n"

  assert(lst[0] == 10 && lst[1] == 30 && lst[2] == 40)
  if lst[0] == 10 && lst[1] == 30 && lst[2] == 40 {
    <: "  PASS: assign from expression\n"
  }
}

function TestAssignInLoop() {
  <: "\nTest assign in loop:\n"

  lst = [0, 0, 0, 0, 0]

  i = 0
  while i < 5 {
    lst[i] = i * i  # Square each index
    i = i + 1
  }

  <: %"  lst after loop = {lst}\n"

  assert(lst[0] == 0 && lst[2] == 4 && lst[4] == 16)
  if lst[0] == 0 && lst[2] == 4 && lst[4] == 16 {
    <: "  PASS: assign in loop\n"
  }
}

function TestAssignAllElements() {
  <: "\nTest assign all elements:\n"

  lst = [1, 2, 3]

  # Replace all elements
  lst[0] = 100
  lst[1] = 200
  lst[2] = 300

  <: %"  lst = {lst}\n"

  sum = 0
  for x : lst {
    sum = sum + x
  }

  assert(sum == 600)
  if sum == 600 {
    <: "  PASS: assign all elements\n"
  }
}

function TestAssignNestedIndex() {
  <: "\nTest nested index assignment:\n"

  lst = [10, 20, 30]
  idx = 1

  # Use variable as index
  lst[idx] = 50
  <: %"  lst after lst[idx] = 50: {lst}\n"

  # Expression as index
  lst[idx + 1] = 60
  <: %"  lst after lst[idx+1] = 60: {lst}\n"

  assert(lst[1] == 50 && lst[2] == 60)
  if lst[1] == 50 && lst[2] == 60 {
    <: "  PASS: nested index assign\n"
  }
}

function TestAssignWithSwap() {
  <: "\nTest swap using assignment:\n"

  lst = [1, 2]

  <: %"  before swap: {lst}\n"

  # Swap elements
  temp = lst[0]
  lst[0] = lst[1]
  lst[1] = temp

  <: %"  after swap: {lst}\n"

  assert(lst[0] == 2 && lst[1] == 1)
  if lst[0] == 2 && lst[1] == 1 {
    <: "  PASS: swap via assignment\n"
  }
}

<: "=== List Element Assignment Tests ===\n"
TestBasicElementAssign()
TestAssignFromVariable()
TestAssignFromExpression()
TestAssignInLoop()
TestAssignAllElements()
TestAssignNestedIndex()
TestAssignWithSwap()
<: "\n=== All Tests Completed ===\n"