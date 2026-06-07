#!al
# Test array append via += and + operators

function TestAppendAugassign() {
  <: "Test += append element:\n"

  arr = [1, 2, 3]
  arr += 4
  <: %"  arr[3] = {arr[3]}\n"
  <: %"  arr.len = {arr.len}\n"

  assert(arr[3] == 4 && arr.len == 4)
  if arr[3] == 4 && arr.len == 4 {
    <: "  PASS: += append element\n"
  }
}

function TestAppendBinaryNew() {
  <: "\nTest + creates new array (original unchanged):\n"

  arr = [1, 2]
  new = arr + 3
  <: %"  arr.len = {arr.len}\n"
  <: %"  new.len = {new.len}\n"
  <: %"  new[2] = {new[2]}\n"

  assert(arr.len == 2 && new.len == 3 && new[2] == 3)
  if arr.len == 2 && new.len == 3 && new[2] == 3 {
    <: "  PASS: + creates new array\n"
  }
}

function TestAppendTwice() {
  <: "\nTest append multiple elements:\n"

  arr = [1]
  arr += 2
  arr += 3
  <: %"  arr[0] = {arr[0]}\n"
  <: %"  arr[1] = {arr[1]}\n"
  <: %"  arr[2] = {arr[2]}\n"

  assert(arr[0] == 1 && arr[1] == 2 && arr[2] == 3)
  if arr[0] == 1 && arr[1] == 2 && arr[2] == 3 {
    <: "  PASS: multiple appends\n"
  }
}

function TestAppendToEmpty() {
  <: "\nTest append to empty array:\n"

  arr = []
  arr += 42
  <: %"  arr[0] = {arr[0]}\n"
  <: %"  arr.len = {arr.len}\n"

  assert(arr[0] == 42 && arr.len == 1)
  if arr[0] == 42 && arr.len == 1 {
    <: "  PASS: append to empty\n"
  }
}

function TestAppendDifferentTypes() {
  <: "\nTest append different types:\n"

  arr = [1]
  arr += "hello"
  <: %"  arr[1] = {arr[1]}\n"

  arr += true
  <: %"  arr[2] = {arr[2]}\n"

  arr += 3.14
  <: %"  arr[3] = {arr[3]}\n"

  assert(arr.len == 4 && arr[3] == 3.14)
  if arr.len == 4 && arr[3] == 3.14 {
    <: "  PASS: append different types\n"
  }
}

function TestArrayConcatViaPlus() {
  <: "\nTest array + array concatenation:\n"

  arr1 = [1, 2]
  arr2 = [3, 4]
  result = arr1 + arr2
  <: %"  result[0] = {result[0]}\n"
  <: %"  result[1] = {result[1]}\n"
  <: %"  result[2] = {result[2]}\n"
  <: %"  result[3] = {result[3]}\n"
  <: %"  result.len = {result.len}\n"

  assert(result[0] == 1 && result[1] == 2 && result[2] == 3 && result[3] == 4 && result.len == 4)
  if result[0] == 1 && result[1] == 2 && result[2] == 3 && result[3] == 4 && result.len == 4 {
    <: "  PASS: array concatenation\n"
  }

  <: %"  arr1.len (unchanged) = {arr1.len}\n"
  assert(arr1.len == 2)
  if arr1.len == 2 {
    <: "  PASS: array1 unchanged after concat\n"
  }
}

<: "=== Array Append Tests ===\n"
TestAppendAugassign()
TestAppendBinaryNew()
TestAppendTwice()
TestAppendToEmpty()
TestAppendDifferentTypes()
TestArrayConcatViaPlus()
<: "\n=== All Tests Completed ===\n"
