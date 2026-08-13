#!al
# Test lists with mixed types: (int, float, string)

function TestIntFloatMixed() {
  <: "Test int and float mixed:\n"

  lst = [1, 2.5, 3, 4.75]
  <: %"  mixed int/float = {lst}\n"

  <: %"  lst[0] = {lst[0]} (int)\n"
  <: %"  lst[1] = {lst[1]} (float)\n"

  # Operations on mixed
  sum = 0
  for x : lst {
    sum = sum + x
  }
  <: %"  sum = {sum}\n"

  <: "  PASS: int/float mixed\n"
}

function TestNumberStringMixed() {
  <: "\nTest number and string mixed:\n"

  lst = [10, "hello", 20, "world"]
  <: %"  mixed number/str = {lst}\n"

  <: %"  lst[0] = {lst[0]}\n"
  <: %"  lst[1] = {lst[1]}\n"

  <: "  PASS: number/str mixed\n"
}

function TestAllTypesMixed() {
  <: "\nTest all types mixed:\n"

  lst = [1, 2.5, "text", true, false]
  <: %"  all types = {lst}\n"

  <: %"  lst[0] = {lst[0]}\n"
  <: %"  lst[1] = {lst[1]}\n"
  <: %"  lst[2] = {lst[2]}\n"
  <: %"  lst[3] = {lst[3]}\n"
  <: %"  lst[4] = {lst[4]}\n"

  <: "  PASS: all types mixed\n"
}

function TestMixedIteration() {
  <: "\nTest mixed iteration:\n"

  lst = [100, 3.14, "test"]

  for x : lst {
    <: %"  element: {x}\n"
  }

  <: "  PASS: mixed iteration\n"
}

function TestMixedAsParam() {
  <: "\nTest mixed as param:\n"

  function ProcessMixed(mix) {
    <: %"  received: {mix}\n"
    <: %"  len: {mix.len}\n"
    return mix.len
  }

  result = ProcessMixed([1, "two", 3.0])
  <: %"  result = {result}\n"

  assert(result == 3)
  if result == 3 {
    <: "  PASS: mixed as param\n"
  }
}

function TestMixedWithBool() {
  <: "\nTest mixed with booleans:\n"

  lst = [true, false, 1, 0]
  <: %"  bool mixed = {lst}\n"

  <: %"  lst[0] = {lst[0]}\n"
  <: %"  lst[1] = {lst[1]}\n"

  <: "  PASS: mixed with bool\n"
}

function TestMixedOperations() {
  <: "\nTest operations on mixed:\n"

  # Only numeric operations
  nums = [10, 20.5, 30]
  sum = 0

  for n : nums {
    sum = sum + n
  }
  <: %"  sum of numeric = {sum}\n"

  assert(sum == 60.5)
  if sum == 60.5 {
    <: "  PASS: mixed numeric operations\n"
  }
}

function TestMixedListLen() {
  <: "\nTest mixed list .len:\n"

  lst = [1, 2.5, "x", true, [1, 2]]
  <: %"  len = {lst.len}\n"

  assert(lst.len == 5)
  if lst.len == 5 {
    <: "  PASS: mixed list len\n"
  }
}

<: "=== Mixed Type List Tests ===\n"
TestIntFloatMixed()
TestNumberStringMixed()
TestAllTypesMixed()
TestMixedIteration()
TestMixedAsParam()
TestMixedWithBool()
TestMixedOperations()
TestMixedListLen()
<: "\n=== All Tests Completed ===\n"