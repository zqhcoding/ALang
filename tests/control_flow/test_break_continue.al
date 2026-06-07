#!al
# Test break and continue functionality

function TestBreakInWhile() {
  <: "Test break in while loop:\n"
  i = 0
  while i < 10 {
    if i == 5 {
      <: "  breaking at i=5\n"
      break
    }
    <: %"  i = {i}\n"
    i = i + 1
  }
  <: "  PASS: break exits loop early\n"
}

function TestContinueInWhile() {
  <: "\nTest continue in while loop:\n"
  i = 0
  count = 0
  while i < 5 {
    i = i + 1
    if i == 3 {
      <: "  skipping i=3\n"
      continue
    }
    count = count + 1
    <: %"  processed i = {i}\n"
  }
  <: %"  count = {count} (expected 4)\n"
  assert(count == 4)
  if count == 4 {
    <: "  PASS: continue skips iteration\n"
  } else {
    <: "  FAIL: count != 4\n"
  }
}

function TestBreakInFor() {
  <: "\nTest break in for loop:\n"
  arr = [1, 2, 3, 4, 5, 6, 7]
  for x : arr {
    if x == 4 {
      <: "  breaking at x=4\n"
      break
    }
    <: %"  x = {x}\n"
  }
  <: "  PASS: break exits for loop early\n"
}

function TestContinueInFor() {
  <: "\nTest continue in for loop:\n"
  arr = [1, 2, 3, 4, 5]
  sum = 0
  for x : arr {
    if x == 3 {
      <: "  skipping x=3\n"
      continue
    }
    sum = sum + x
    <: %"  added x={x}, sum={sum}\n"
  }
  <: %"  final sum = {sum} (expected 12)\n"
  assert(sum == 12)
  if sum == 12 {
    <: "  PASS: continue skips iteration\n"
  } else {
    <: "  FAIL: sum != 12\n"
  }
}

<: "=== Break/Continue Tests ===\n"
TestBreakInWhile()
TestContinueInWhile()
TestBreakInFor()
TestContinueInFor()
<: "\n=== All Tests Completed ===\n"