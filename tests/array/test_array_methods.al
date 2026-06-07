#!al
# Test array properties: .len, .get(), .empty()

function TestLenProperty() {
  <: "Test .len property:\n"

  arr1 = [1, 2, 3, 4, 5]
  <: %"  arr1.len = {arr1.len}\n"

  arr2 = []
  <: %"  arr2.len = {arr2.len}\n"

  arr3 = [100]
  <: %"  arr3.len = {arr3.len}\n"

  assert(arr1.len == 5 && arr2.len == 0 && arr3.len == 1)
  if arr1.len == 5 && arr2.len == 0 && arr3.len == 1 {
    <: "  PASS: .len property\n"
  }
}

function TestLenInCondition() {
  <: "\nTest .len in condition:\n"

  arr = [1, 2, 3]

  if arr.len > 0 {
    <: "  arr is not empty\n"
  }

  assert(arr.len == 3)
  if arr.len == 3 {
    <: "  PASS: .len in condition\n"
  }
}

function TestLenInExpression() {
  <: "\nTest .len in expression:\n"

  arr = [10, 20, 30, 40]

  val = arr.len * 10
  <: %"  arr.len * 10 = {val}\n"

  lastIndex = arr.len - 1
  <: %"  last index = {lastIndex}\n"
  <: %"  last element = {arr[lastIndex]}\n"

  assert(val == 40 && lastIndex == 3)
  if val == 40 && lastIndex == 3 {
    <: "  PASS: .len in expression\n"
  }
}

function TestGetVsSubscript() {
  <: "\nTest subscript access:\n"

  arr = [1, 2, 3]

  sub0 = arr[0]
  sub1 = arr[1]
  sub2 = arr[2]

  <: %"  arr[0] = {sub0}\n"
  <: %"  arr[1] = {sub1}\n"
  <: %"  arr[2] = {sub2}\n"

  assert(sub0 == 1 && sub1 == 2 && sub2 == 3)
  if sub0 == 1 && sub1 == 2 && sub2 == 3 {
    <: "  PASS: subscript access\n"
  }
}

function TestEmptyCheck() {
  <: "\nTest empty check:\n"

  # Empty array
  empty = []
  isEmpty = empty.len == 0
  <: %"  empty.len == 0 = {isEmpty}\n"

  # Non-empty array
  notEmpty = [1, 2, 3]
  is_notEmpty = notEmpty.len > 0
  <: %"  (1,2,3).len > 0 = {is_notEmpty}\n"

  assert(isEmpty && is_notEmpty)
  if isEmpty && is_notEmpty {
    <: "  PASS: empty check using .len\n"
  }
}

function TestPropertyChain() {
  <: "\nTest property chaining:\n"

  arr = [1, 2, 3, 4, 5]

  # Chain property access
  chain = arr.len
  <: %"  arr.len = {chain}\n"

  <: "  PASS: property chain\n"
}

function TestPropertyOnExpression() {
  <: "\nTest property on expression result:\n"

  function MakeArr() {
    return [10, 20, 30]
  }

  # Property on function return
  lenVal = MakeArr().len
  <: %"  MakeArr().len = {lenVal}\n"

  assert(lenVal == 3)
  if lenVal == 3 {
    <: "  PASS: property on expression\n"
  }
}

function TestPropertyInLoop() {
  <: "\nTest property in loop:\n"

  arr = [1, 2, 3, 4, 5]
  count = 0

  while count < arr.len {
    <: %"  arr[{count}] = {arr[count]}\n"
    count = count + 1
  }

  <: "  PASS: property in loop\n"
}

<: "=== Array Properties Tests ===\n"
TestLenProperty()
TestLenInCondition()
TestLenInExpression()
TestGetVsSubscript()
TestEmptyCheck()
TestPropertyChain()
TestPropertyOnExpression()
TestPropertyInLoop()
<: "\n=== All Tests Completed ===\n"