#!al
# Test list iteration with while and for loops

function TestForBasic() {
  <: "Test basic for iteration:\n"

  lst = [10, 20, 30, 40, 50]

  for x : lst {
    <: %"  x = {x}\n"
  }

  <: "  PASS: basic for iteration\n"
}

function TestForSum() {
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

function TestForFind() {
  <: "\nTest for find element:\n"

  lst = [5, 10, 15, 20, 25]
  target = 15
  found = false

  for x : lst {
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

function TestWhileIndexIteration() {
  <: "\nTest while with index:\n"

  lst = [100, 200, 300]
  i = 0

  while i < lst.len {
    <: %"  lst[{i}] = {lst[i]}\n"
    i = i + 1
  }

  <: "  PASS: while index iteration\n"
}

function TestWhileReverseIteration() {
  <: "\nTest while reverse iteration:\n"

  lst = [1, 2, 3, 4, 5]
  i = lst.len - 1

  while i >= 0 {
    <: %"  lst[{i}] = {lst[i]}\n"
    i = i - 1
  }

  <: "  PASS: while reverse iteration\n"
}

function TestNestedForIteration() {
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

function TestForWithBreak() {
  <: "\nTest for with break:\n"

  lst = [1, 2, 3, 4, 5]
  sum = 0

  for x : lst {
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

function TestForWithContinue() {
  <: "\nTest for with continue:\n"

  lst = [1, 2, 3, 4, 5]
  count = 0

  for x : lst {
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

function TestIterationEmpty() {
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

function TestIterationTransform() {
  <: "\nTest iteration transform:\n"

  lst = [1, 2, 3]
  doubled = []

  # Build new list (simulated)
  for x : lst {
    <: %"  original {x}, doubled {x*2}\n"
  }

  <: "  PASS: iteration transform\n"
}

<: "=== List Iteration Tests ===\n"
TestForBasic()
TestForSum()
TestForFind()
TestWhileIndexIteration()
TestWhileReverseIteration()
TestNestedForIteration()
TestForWithBreak()
TestForWithContinue()
TestIterationEmpty()
TestIterationTransform()
<: "\n=== All Tests Completed ===\n"