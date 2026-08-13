#!al
# Test list creation syntax []

function TestBasicList() {
  <: "Test basic list creation:\n"

  # Integer list
  intList = [1, 2, 3, 4, 5]
  <: %"  intList = {intList}\n"
  <: %"  intList.len = {intList.len}\n"

  assert(intList.len == 5)
  if intList.len == 5 {
    <: "  PASS: basic integer list\n"
  }
}

function TestSingleElement() {
  <: "\nTest single element list:\n"

  # Single element list (use [] syntax)
  single = [42]
  <: %"  single = {single}\n"
  <: %"  single.len = {single.len}\n"

  assert(single.len == 1)
  if single.len == 1 {
    <: "  PASS: single element list\n"
  }
}

function TestLargeList() {
  <: "\nTest large list:\n"

  # 20 elements
  large = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20]
  <: %"  large.len = {large.len}\n"

  # Sum verification
  sum = 0
  for x : large {
    sum = sum + x
  }
  <: %"  sum of large = {sum}\n"

  assert(sum == 210)
  if sum == 210 {
    <: "  PASS: large list\n"
  }
}

function TestVariableElements() {
  <: "\nTest list with variable elements:\n"

  a = 10
  b = 20
  c = 30

  # Variables as elements
  varList = [a, b, c, a + b]
  <: %"  varList = {varList}\n"
  <: %"  varList[3] = {varList[3]}\n"

  assert(varList[3] == 30)
  if varList[3] == 30 {
    <: "  PASS: variable elements\n"
  }
}

function TestExpressionElements() {
  <: "\nTest list with expression elements:\n"

  # Expressions as elements
  exprList = [1 + 1, 2 * 2, 10 - 5, 100 / 10]
  <: %"  exprList = {exprList}\n"

  <: %"  exprList[0] = {exprList[0]}\n"
  <: %"  exprList[1] = {exprList[1]}\n"

  assert(exprList[0] == 2 && exprList[1] == 4)
  if exprList[0] == 2 && exprList[1] == 4 {
    <: "  PASS: expression elements\n"
  }
}

function TestListFromFunction() {
  <: "\nTest list returned from function:\n"

  function MakeList(n) {
    lst = [n, n * 2, n * 3]
    return lst
  }

  resultList = MakeList(5)
  <: %"  MakeList(5) = {resultList}\n"

  assert(resultList[2] == 15)
  if resultList[2] == 15 {
    <: "  PASS: list from function\n"
  }
}

function TestListInExpression() {
  <: "\nTest list in expressions:\n"

  lst1 = [1, 2, 3]
  lst2 = [10, 20, 30]

  # List indexing in expression
  val = lst1[0] + lst2[0]
  <: %"  lst1[0] + lst2[0] = {val}\n"

  assert(val == 11)
  if val == 11 {
    <: "  PASS: list in expression\n"
  }
}

function TestListComparison() {
  <: "\nTest list element comparison:\n"

  lst = [5, 10, 15]

  assert(lst[0] < lst[1] && lst[1] < lst[2])
  if lst[0] < lst[1] && lst[1] < lst[2] {
    <: "  PASS: list element comparison\n"
  }
}

<: "=== List Creation Tests ===\n"
TestBasicList()
TestSingleElement()
TestLargeList()
TestVariableElements()
TestExpressionElements()
TestListFromFunction()
TestListInExpression()
TestListComparison()
<: "\n=== All Tests Completed ===\n"