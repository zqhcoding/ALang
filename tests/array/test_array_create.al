#!al
# Test array creation syntax []

function TestBasicArray() {
  <: "Test basic array creation:\n"

  # Integer array
  intArr = [1, 2, 3, 4, 5]
  <: %"  intArr = {intArr}\n"
  <: %"  intArr.len = {intArr.len}\n"

  assert(intArr.len == 5)
  if intArr.len == 5 {
    <: "  PASS: basic integer array\n"
  }
}

function TestSingleElement() {
  <: "\nTest single element array:\n"

  # Single element list (use [] syntax)
  single = [42]
  <: %"  single = {single}\n"
  <: %"  single.len = {single.len}\n"

  assert(single.len == 1)
  if single.len == 1 {
    <: "  PASS: single element array\n"
  }
}

function TestLargeArray() {
  <: "\nTest large array:\n"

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
    <: "  PASS: large array\n"
  }
}

function TestVariableElements() {
  <: "\nTest array with variable elements:\n"

  a = 10
  b = 20
  c = 30

  # Variables as elements
  varArr = [a, b, c, a + b]
  <: %"  varArr = {varArr}\n"
  <: %"  varArr[3] = {varArr[3]}\n"

  assert(varArr[3] == 30)
  if varArr[3] == 30 {
    <: "  PASS: variable elements\n"
  }
}

function TestExpressionElements() {
  <: "\nTest array with expression elements:\n"

  # Expressions as elements
  exprArr = [1 + 1, 2 * 2, 10 - 5, 100 / 10]
  <: %"  exprArr = {exprArr}\n"

  <: %"  exprArr[0] = {exprArr[0]}\n"
  <: %"  exprArr[1] = {exprArr[1]}\n"

  assert(exprArr[0] == 2 && exprArr[1] == 4)
  if exprArr[0] == 2 && exprArr[1] == 4 {
    <: "  PASS: expression elements\n"
  }
}

function TestArrayFromFunction() {
  <: "\nTest array returned from function:\n"

  function MakeArray(n) {
    arr = [n, n * 2, n * 3]
    return arr
  }

  resultArr = MakeArray(5)
  <: %"  MakeArray(5) = {resultArr}\n"

  assert(resultArr[2] == 15)
  if resultArr[2] == 15 {
    <: "  PASS: array from function\n"
  }
}

function TestArrayInExpression() {
  <: "\nTest array in expressions:\n"

  arr1 = [1, 2, 3]
  arr2 = [10, 20, 30]

  # Array indexing in expression
  val = arr1[0] + arr2[0]
  <: %"  arr1[0] + arr2[0] = {val}\n"

  assert(val == 11)
  if val == 11 {
    <: "  PASS: array in expression\n"
  }
}

function TestArrayComparison() {
  <: "\nTest array element comparison:\n"

  arr = [5, 10, 15]

  assert(arr[0] < arr[1] && arr[1] < arr[2])
  if arr[0] < arr[1] && arr[1] < arr[2] {
    <: "  PASS: array element comparison\n"
  }
}

<: "=== Array Creation Tests ===\n"
TestBasicArray()
TestSingleElement()
TestLargeArray()
TestVariableElements()
TestExpressionElements()
TestArrayFromFunction()
TestArrayInExpression()
TestArrayComparison()
<: "\n=== All Tests Completed ===\n"