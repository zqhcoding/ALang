#!al
# Test empty list syntax ()

function TestEmptyList() {
  <: "Test empty list:\n"

  # Empty list literal
  empty = []
  <: %"  empty = {empty}\n"
  <: %"  empty.len = {empty.len}\n"

  assert(empty.len == 0)
  if empty.len == 0 {
    <: "  PASS: empty list\n"
  }
}

function TestEmptyListIteration() {
  <: "\nTest iteration over empty list:\n"

  emptyList = []
  count = 0

  for x : emptyList {
    count = count + 1
  }

  <: %"  iterations over empty: {count}\n"

  assert(count == 0)
  if count == 0 {
    <: "  PASS: empty list iteration\n"
  }
}

function TestEmptyListMethods() {
  <: "\nTest properties on empty list:\n"

  empty = []
  <: %"  len = {empty.len}\n"

  # These methods should work or return empty/false
  <: %"  empty list is empty\n"

  assert(empty.len == 0)
  if empty.len == 0 {
    <: "  PASS: empty list properties\n"
  }
}

function TestEmptyVsNone() {
  <: "\nTest empty list vs undefined:\n"

  empty = []
  <: %"  empty.len = {empty.len}\n"

  # Empty is valid, not undefined
  assert(empty.len == 0)
  if empty.len == 0 {
    <: "  PASS: empty is valid\n"
  }
}

function TestEmptyListAsParam() {
  <: "\nTest empty list as parameter:\n"

  function process(lst) {
    if lst.len == 0 {
      return "empty"
    }
    return "not empty"
  }

  result = process([])
  <: %"  process([]) = \"{result}\"\n"

  assert(result == "empty")
  if result == "empty" {
    <: "  PASS: empty list as param\n"
  }
}

function TestEmptyListCondition() {
  <: "\nTest empty list in condition:\n"

  empty = []

  assert(empty.len == 0)
  if empty.len == 0 {
    <: "  PASS: empty list condition\n"
  } else {
    <: "  FAIL: empty should have len 0\n"
  }
}

<: "=== Empty List Tests ===\n"
TestEmptyList()
TestEmptyListIteration()
TestEmptyListMethods()
TestEmptyVsNone()
TestEmptyListAsParam()
TestEmptyListCondition()
<: "\n=== All Tests Completed ===\n"