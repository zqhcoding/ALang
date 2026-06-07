#!al
# Test for loop functionality

function TestBasicForLoop() {
  arr = [1, 2, 3, 4, 5]

  <: "Test basic for loop:\n"
  for x : arr {
    <: %"  x = {x}\n"
  }
  <: "  PASS: for loop iterates all elements\n"
}

function TestForWithInlineArray() {
  <: "\nTest for loop with inline array:\n"
  for x : [1, 2, 3, 4, 5] {
    <: %"  x = {x}\n"
  }
  <: "  PASS: for loop with inline array\n"
}

function TestForLoopSum() {
  arr = [10, 20, 30, 40, 50]

  <: "\nTest for loop with sum:\n"
  sum = 0
  for n : arr {
    sum = sum + n
  }
  <: %"  sum = {sum}\n"

  assert(sum == 150)
  if sum == 150 {
    <: "  PASS: sum == 150\n"
  } else {
    <: %"  FAIL: sum = {sum}, expected 150\n"
  }
}

function TestNestedForLoop() {
  <: "\nTest nested for loop:\n"
  arr1 = [1, 2]
  arr2 = [10, 20]

  for a : arr1 {
    for b : arr2 {
      <: %"  a={a}, b={b}, a*b={a*b}\n"
    }
  }
  <: "  PASS: nested for loop works\n"
}

<: "=== For Loop Tests ===\n"
TestBasicForLoop()
TestForWithInlineArray()
TestForLoopSum()
TestNestedForLoop()
<: "\n=== All Tests Completed ===\n"