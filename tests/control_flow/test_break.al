#!al
# Test break statement in loops

function test_break_in_while() {
  <: "Test break in while loop:\n"

  # Basic break
  i = 0
  while i < 100 {
    if i == 5 {
      <: "  breaking at i=5\n"
      break
    }
    <: %"  i = {i}\n"
    i = i + 1
  }
  <: %"  after break, i = {i}\n"

  assert(i == 5)
  if i == 5 {
    <: "  PASS: break exits while loop\n"
  }
}

function test_break_condition_met() {
  <: "\nTest break when condition met:\n"

  # Search and break
  target = 42
  found = false
  pos = 0
  while pos < 1000 {
    # Simulating search
    check_val = pos * 3 + 6
    if check_val == target {
      found = true
      <: %"  found at pos={pos}\n"
      break
    }
    pos = pos + 1
  }

  assert(found && pos == 12)
  if found && pos == 12 {
    <: "  PASS: break after finding target\n"
  }
}

function test_break_in_nested_while() {
  <: "\nTest break in nested while:\n"

  # Break from inner loop
  outer_count = 0
  outer = 0
  while outer < 5 {
    inner = 0
    while inner < 10 {
      if inner == 3 {
        <: %"  inner break at outer={outer}, inner={inner}\n"
        break
      }
      inner = inner + 1
    }
    outer_count = outer_count + inner
    <: %"  after inner loop, inner={inner}\n"
    outer = outer + 1
  }
  <: %"  outer_count={outer_count}\n"

  # Each inner loop breaks at 3, so inner=3 each time
  # outer_count = 3 * 5 = 15
  assert(outer_count == 15)
  if outer_count == 15 {
    <: "  PASS: break in nested while (inner only)\n"
  }
}

function test_break_from_outer_while() {
  <: "\nTest break from outer while (flag pattern):\n"

  # Use flag to break outer
  stop_all = false
  outer = 0
  while outer < 10 && not stop_all {
    inner = 0
    while inner < 5 {
      if outer == 3 && inner == 2 {
        <: %"  setting stop flag at outer={outer}, inner={inner}\n"
        stop_all = true
        break
      }
      inner = inner + 1
    }
    if not stop_all {
      outer = outer + 1
    }
  }
  <: %"  final outer={outer}\n"

  assert(outer == 3)
  if outer == 3 {
    <: "  PASS: outer break via flag\n"
  }
}

function test_break_in_for() {
  <: "\nTest break in for loop:\n"

  arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
  sum = 0
  for x : arr {
    if x == 5 {
      <: %"  breaking at x={x}\n"
      break
    }
    sum = sum + x
    <: %"  added x={x}, sum={sum}\n"
  }
  <: %"  final sum={sum}\n"

  assert(sum == 10)
  if sum == 10 {
    <: "  PASS: break in for loop\n"
  }
}

function test_break_early_exit_pattern() {
  <: "\nTest break early exit pattern:\n"

  # Find first even number
  nums = [1, 3, 5, 6, 7, 9]
  first_even = -1
  for n : nums {
    if n % 2 == 0 {
      first_even = n
      <: %"  found first even: {n}\n"
      break
    }
  }
  <: %"  first_even = {first_even}\n"

  assert(first_even == 6)
  if first_even == 6 {
    <: "  PASS: break early exit pattern\n"
  }
}

function test_multiple_breaks() {
  <: "\nTest multiple break conditions:\n"

  i = 0
  max_val = 50
  min_val = 10
  result = 0

  while i < 100 {
    val = i * 2
    if val > max_val {
      <: %"  break: val > max_val (val={val})\n"
      break
    }
    if val < min_val {
      # Skip, don't break
      i = i + 1
      continue
    }
    result = result + val
    <: %"  i={i}, val={val}, result={result}\n"
    i = i + 1
  }
  <: %"  final result={result}\n"

  assert(result > 0)
  if result > 0 {
    <: "  PASS: multiple break conditions\n"
  }
}

<: "=== Break Statement Tests ===\n"
test_break_in_while()
test_break_condition_met()
test_break_in_nested_while()
test_break_from_outer_while()
test_break_in_for()
test_break_early_exit_pattern()
test_multiple_breaks()
<: "\n=== All Tests Completed ===\n"