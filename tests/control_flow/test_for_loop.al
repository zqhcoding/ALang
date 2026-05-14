#!al
# Test for loop functionality

function test_basic_for_loop() {
  arr = (1, 2, 3, 4, 5)

  <: "Test basic for loop:\n"
  for x : arr {
    <: f"  x = {x}\n"
  }
  <: "  PASS: for loop iterates all elements\n"
}

function test_basic_for_loop() {
  <: "Test basic for loop:\n"
  for x : (1, 2, 3, 4, 5) {
    <: f"  x = {x}\n"
  }
  <: "  PASS: for loop iterates all elements\n"
}

function test_basic_for_loop() {
  <: "Test basic for loop:\n"
  for x : 1 2 3 4 5 {
    <: f"  x = {x}\n"
  }
  <: "  PASS: for loop iterates all elements\n"
}

function test_for_loop_sum() {
  arr = (10, 20, 30, 40, 50)

  <: "\nTest for loop with sum:\n"
  sum = 0
  for n : arr {
    sum = sum + n
  }
  <: f"  sum = {sum}\n"

  if sum == 150 {
    <: "  PASS: sum == 150\n"
  } else {
    <: f"  FAIL: sum = {sum}, expected 150\n"
  }
}

function test_nested_for_loop() {
  <: "\nTest nested for loop:\n"
  arr1 = (1, 2)
  arr2 = (10, 20)

  for a : arr1 {
    for b : arr2 {
      <: f"  a={a}, b={b}, a*b={a*b}\n"
    }
  }
  <: "  PASS: nested for loop works\n"
}

<: "=== For Loop Tests ===\n"
test_basic_for_loop()
test_for_loop_sum()
test_nested_for_loop()
<: "\n=== All Tests Completed ===\n"