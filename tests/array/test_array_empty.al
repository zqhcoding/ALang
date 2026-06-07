#!al
# Test empty array syntax ()

function TestEmptyArray() {
  <: "Test empty array:\n"

  # Empty array literal
  empty = []
  <: %"  empty = {empty}\n"
  <: %"  empty.len = {empty.len}\n"

  assert(empty.len == 0)
  if empty.len == 0 {
    <: "  PASS: empty array\n"
  }
}

function TestEmptyArrayIteration() {
  <: "\nTest iteration over empty array:\n"

  emptyArr = []
  count = 0

  for x : emptyArr {
    count = count + 1
  }

  <: %"  iterations over empty: {count}\n"

  assert(count == 0)
  if count == 0 {
    <: "  PASS: empty array iteration\n"
  }
}

function TestEmptyArrayMethods() {
  <: "\nTest properties on empty array:\n"

  empty = []
  <: %"  len = {empty.len}\n"

  # These methods should work or return empty/false
  <: %"  empty array is empty\n"

  assert(empty.len == 0)
  if empty.len == 0 {
    <: "  PASS: empty array properties\n"
  }
}

function TestEmptyVsNone() {
  <: "\nTest empty array vs undefined:\n"

  empty = []
  <: %"  empty.len = {empty.len}\n"

  # Empty is valid, not undefined
  assert(empty.len == 0)
  if empty.len == 0 {
    <: "  PASS: empty is valid\n"
  }
}

function TestEmptyArrayAsParam() {
  <: "\nTest empty array as parameter:\n"

  function process(arr) {
    if arr.len == 0 {
      return "empty"
    }
    return "not empty"
  }

  result = process([])
  <: %"  process([]) = \"{result}\"\n"

  assert(result == "empty")
  if result == "empty" {
    <: "  PASS: empty array as param\n"
  }
}

function TestEmptyArrayCondition() {
  <: "\nTest empty array in condition:\n"

  empty = []

  assert(empty.len == 0)
  if empty.len == 0 {
    <: "  PASS: empty array condition\n"
  } else {
    <: "  FAIL: empty should have len 0\n"
  }
}

<: "=== Empty Array Tests ===\n"
TestEmptyArray()
TestEmptyArrayIteration()
TestEmptyArrayMethods()
TestEmptyVsNone()
TestEmptyArrayAsParam()
TestEmptyArrayCondition()
<: "\n=== All Tests Completed ===\n"