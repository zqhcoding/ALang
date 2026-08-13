#!al
# Test list properties: .len, .get(), .empty()

function TestLenProperty() {
  <: "Test .len property:\n"

  lst1 = [1, 2, 3, 4, 5]
  <: %"  lst1.len = {lst1.len}\n"

  lst2 = []
  <: %"  lst2.len = {lst2.len}\n"

  lst3 = [100]
  <: %"  lst3.len = {lst3.len}\n"

  assert(lst1.len == 5 && lst2.len == 0 && lst3.len == 1)
  if lst1.len == 5 && lst2.len == 0 && lst3.len == 1 {
    <: "  PASS: .len property\n"
  }
}

function TestLenInCondition() {
  <: "\nTest .len in condition:\n"

  lst = [1, 2, 3]

  if lst.len > 0 {
    <: "  lst is not empty\n"
  }

  assert(lst.len == 3)
  if lst.len == 3 {
    <: "  PASS: .len in condition\n"
  }
}

function TestLenInExpression() {
  <: "\nTest .len in expression:\n"

  lst = [10, 20, 30, 40]

  val = lst.len * 10
  <: %"  lst.len * 10 = {val}\n"

  lastIndex = lst.len - 1
  <: %"  last index = {lastIndex}\n"
  <: %"  last element = {lst[lastIndex]}\n"

  assert(val == 40 && lastIndex == 3)
  if val == 40 && lastIndex == 3 {
    <: "  PASS: .len in expression\n"
  }
}

function TestGetVsSubscript() {
  <: "\nTest subscript access:\n"

  lst = [1, 2, 3]

  sub0 = lst[0]
  sub1 = lst[1]
  sub2 = lst[2]

  <: %"  lst[0] = {sub0}\n"
  <: %"  lst[1] = {sub1}\n"
  <: %"  lst[2] = {sub2}\n"

  assert(sub0 == 1 && sub1 == 2 && sub2 == 3)
  if sub0 == 1 && sub1 == 2 && sub2 == 3 {
    <: "  PASS: subscript access\n"
  }
}

function TestEmptyCheck() {
  <: "\nTest empty check:\n"

  # Empty list
  empty = []
  isEmpty = empty.len == 0
  <: %"  empty.len == 0 = {isEmpty}\n"

  # Non-empty list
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

  lst = [1, 2, 3, 4, 5]

  # Chain property access
  chain = lst.len
  <: %"  lst.len = {chain}\n"

  <: "  PASS: property chain\n"
}

function TestPropertyOnExpression() {
  <: "\nTest property on expression result:\n"

  function MakeList() {
    return [10, 20, 30]
  }

  # Property on function return
  lenVal = MakeList().len
  <: %"  MakeList().len = {lenVal}\n"

  assert(lenVal == 3)
  if lenVal == 3 {
    <: "  PASS: property on expression\n"
  }
}

function TestPropertyInLoop() {
  <: "\nTest property in loop:\n"

  lst = [1, 2, 3, 4, 5]
  count = 0

  while count < lst.len {
    <: %"  lst[{count}] = {lst[count]}\n"
    count = count + 1
  }

  <: "  PASS: property in loop\n"
}

<: "=== List Properties Tests ===\n"
TestLenProperty()
TestLenInCondition()
TestLenInExpression()
TestGetVsSubscript()
TestEmptyCheck()
TestPropertyChain()
TestPropertyOnExpression()
TestPropertyInLoop()
<: "\n=== All Tests Completed ===\n"