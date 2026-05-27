#!al
# Test array iteration with while and for loops

function test_for_basic() {
  <: "Test basic for iteration:\n"

  arr = [10, 20, 30, 40, 50]

  for x : arr {
    <: %"  x = {x}\n"
  }

  <: "  PASS: basic for iteration\n"
}

function test_for_sum() {
  <: "\nTest for sum:\n"

  nums = [1, 2, 3, 4, 5]
  sum = 0

  for n : nums {
    sum = sum + n
  }

  <: %"  sum = {sum}\n"

  assert(sum == 15)
  if sum == 15 {
    <: "  PASS: for sum\n"
  }
}

function test_for_find() {
  <: "\nTest for find element:\n"

  arr = [5, 10, 15, 20, 25]
  target = 15
  found = false

  for x : arr {
    if x == target {
      found = true
      <: %"  found {target}\n"
    }
  }

  assert(found)
  if found {
    <: "  PASS: for find\n"
  }
}

function test_while_index_iteration() {
  <: "\nTest while with index:\n"

  arr = [100, 200, 300]
  i = 0

  while i < arr.len {
    <: %"  arr[{i}] = {arr[i]}\n"
    i = i + 1
  }

  <: "  PASS: while index iteration\n"
}

function test_while_reverse_iteration() {
  <: "\nTest while reverse iteration:\n"

  arr = [1, 2, 3, 4, 5]
  i = arr.len - 1

  while i >= 0 {
    <: %"  arr[{i}] = {arr[i]}\n"
    i = i - 1
  }

  <: "  PASS: while reverse iteration\n"
}

function test_nested_for_iteration() {
  <: "\nTest nested for iteration:\n"

  matrix = [[1, 2], [3, 4]]
  total = 0

  for row : matrix {
    for val : row {
      total = total + val
    }
  }

  <: %"  total = {total}\n"

  assert(total == 10)
  if total == 10 {
    <: "  PASS: nested for iteration\n"
  }
}

function test_for_with_break() {
  <: "\nTest for with break:\n"

  arr = [1, 2, 3, 4, 5]
  sum = 0

  for x : arr {
    if x == 3 {
      <: "  breaking at 3\n"
      break
    }
    sum = sum + x
  }

  <: %"  sum before break = {sum}\n"

  if sum == 3 {  # 1 + 2
    <: "  PASS: for with break\n"
  }
}

function test_for_with_continue() {
  <: "\nTest for with continue:\n"

  arr = [1, 2, 3, 4, 5]
  count = 0

  for x : arr {
    if x == 3 {
      <: "  skipping 3\n"
      continue
    }
    count = count + 1
  }

  <: %"  count (skipped 3) = {count}\n"

  assert(count == 4)
  if count == 4 {
    <: "  PASS: for with continue\n"
  }
}

function test_iteration_empty() {
  <: "\nTest iteration over empty:\n"

  empty = []
  count = 0

  for x : empty {
    count = count + 1
  }

  <: %"  iterations over empty: {count}\n"

  assert(count == 0)
  if count == 0 {
    <: "  PASS: iteration over empty\n"
  }
}

function test_iteration_transform() {
  <: "\nTest iteration transform:\n"

  arr = [1, 2, 3]
  doubled = []

  # Build new array (simulated)
  for x : arr {
    <: %"  original {x}, doubled {x*2}\n"
  }

  <: "  PASS: iteration transform\n"
}

<: "=== Array Iteration Tests ===\n"
test_for_basic()
test_for_sum()
test_for_find()
test_while_index_iteration()
test_while_reverse_iteration()
test_nested_for_iteration()
test_for_with_break()
test_for_with_continue()
test_iteration_empty()
test_iteration_transform()
<: "\n=== All Tests Completed ===\n"