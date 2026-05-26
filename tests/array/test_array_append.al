#!al
# Test array append via += and + operators

function test_append_augassign() {
  <: "Test += append element:\n"

  arr = [1, 2, 3]
  arr += 4
  <: f"  arr[3] = {arr[3]}\n"
  <: f"  arr.len = {arr.len}\n"

  assert(arr[3] == 4 && arr.len == 4)
  if arr[3] == 4 && arr.len == 4 {
    <: "  PASS: += append element\n"
  }
}

function test_append_binary_new() {
  <: "\nTest + creates new array (original unchanged):\n"

  arr = [1, 2]
  new = arr + 3
  <: f"  arr.len = {arr.len}\n"
  <: f"  new.len = {new.len}\n"
  <: f"  new[2] = {new[2]}\n"

  assert(arr.len == 2 && new.len == 3 && new[2] == 3)
  if arr.len == 2 && new.len == 3 && new[2] == 3 {
    <: "  PASS: + creates new array\n"
  }
}

function test_append_twice() {
  <: "\nTest append multiple elements:\n"

  arr = [1]
  arr += 2
  arr += 3
  <: f"  arr[0] = {arr[0]}\n"
  <: f"  arr[1] = {arr[1]}\n"
  <: f"  arr[2] = {arr[2]}\n"

  assert(arr[0] == 1 && arr[1] == 2 && arr[2] == 3)
  if arr[0] == 1 && arr[1] == 2 && arr[2] == 3 {
    <: "  PASS: multiple appends\n"
  }
}

function test_append_to_empty() {
  <: "\nTest append to empty array:\n"

  arr = []
  arr += 42
  <: f"  arr[0] = {arr[0]}\n"
  <: f"  arr.len = {arr.len}\n"

  assert(arr[0] == 42 && arr.len == 1)
  if arr[0] == 42 && arr.len == 1 {
    <: "  PASS: append to empty\n"
  }
}

function test_append_different_types() {
  <: "\nTest append different types:\n"

  arr = [1]
  arr += "hello"
  <: f"  arr[1] = {arr[1]}\n"

  arr += true
  <: f"  arr[2] = {arr[2]}\n"

  arr += 3.14
  <: f"  arr[3] = {arr[3]}\n"

  assert(arr.len == 4 && arr[3] == 3.14)
  if arr.len == 4 && arr[3] == 3.14 {
    <: "  PASS: append different types\n"
  }
}

function test_array_concat_via_plus() {
  <: "\nTest array + array concatenation:\n"

  arr1 = [1, 2]
  arr2 = [3, 4]
  result = arr1 + arr2
  <: f"  result[0] = {result[0]}\n"
  <: f"  result[1] = {result[1]}\n"
  <: f"  result[2] = {result[2]}\n"
  <: f"  result[3] = {result[3]}\n"
  <: f"  result.len = {result.len}\n"

  assert(result[0] == 1 && result[1] == 2 && result[2] == 3 && result[3] == 4 && result.len == 4)
  if result[0] == 1 && result[1] == 2 && result[2] == 3 && result[3] == 4 && result.len == 4 {
    <: "  PASS: array concatenation\n"
  }

  <: f"  arr1.len (unchanged) = {arr1.len}\n"
  assert(arr1.len == 2)
  if arr1.len == 2 {
    <: "  PASS: array1 unchanged after concat\n"
  }
}

<: "=== Array Append Tests ===\n"
test_append_augassign()
test_append_binary_new()
test_append_twice()
test_append_to_empty()
test_append_different_types()
test_array_concat_via_plus()
<: "\n=== All Tests Completed ===\n"
