#!al
# Test continue statement in loops

function TestContinueInWhile() {
  <: "Test continue in while loop:\n"

  # Skip even numbers
  i = 0
  count = 0
  while i < 10 {
    i = i + 1
    if i % 2 == 0 {
      <: %"  skipping i={i} (even)\n"
      continue
    }
    count = count + 1
    <: %"  processed i={i} (odd), count={count}\n"
  }
  <: %"  final count={count}\n"

  # 5 odd numbers in 1..10
  assert(count == 5)
  if count == 5 {
    <: "  PASS: continue skips iteration in while\n"
  }
}

function TestContinueSkipSpecific() {
  <: "\nTest continue skip specific values:\n"

  # Skip value 3
  vals = [1, 2, 3, 4, 5]
  sum = 0
  skipped = false
  for v : vals {
    if v == 3 {
      <: "  skipping v=3\n"
      skipped = true
      continue
    }
    sum = sum + v
    <: %"  added v={v}, sum={sum}\n"
  }
  <: %"  final sum={sum}\n"

  # 1+2+4+5 = 12
  assert(sum == 12 && skipped)
  if sum == 12 && skipped {
    <: "  PASS: continue skip specific value\n"
  }
}

function TestContinueInNestedWhile() {
  <: "\nTest continue in nested while:\n"

  # Continue in inner loop
  outerSum = 0
  outer = 0
  while outer < 3 {
    innerSum = 0
    inner = 0
    while inner < 5 {
      inner = inner + 1
      if inner == 3 {
        <: %"  inner continue at outer={outer}, inner={inner}\n"
        continue
      }
      innerSum = innerSum + inner
    }
    outerSum = outerSum + innerSum
    <: %"  outer={outer}, inner_sum={innerSum}\n"
    outer = outer + 1
  }
  <: %"  outer_sum={outerSum}\n"

  # innerSum = 1+2+4+5 = 12 each time, outerSum = 12*3 = 36
  assert(outerSum == 36)
  if outerSum == 36 {
    <: "  PASS: continue in nested while\n"
  }
}

function TestContinueVsBreak() {
  <: "\nTest continue vs break difference:\n"

  # Using continue - all iterations run
  contSum = 0
  i = 0
  while i < 5 {
    i = i + 1
    if i == 3 {
      continue
    }
    contSum = contSum + i
  }
  <: %"  continue: sum={contSum}\n"

  # Using break - stops at 3
  breakSum = 0
  j = 0
  while j < 5 {
    j = j + 1
    if j == 3 {
      break
    }
    breakSum = breakSum + j
  }
  <: %"  break: sum={breakSum}\n"

  # continue: 1+2+4+5 = 12
  # break: 1+2 = 3
  assert(contSum == 12 && breakSum == 3)
  if contSum == 12 && breakSum == 3 {
    <: "  PASS: continue vs break difference\n"
  }
}

function TestContinueInFor() {
  <: "\nTest continue in for loop:\n"

  arr = [10, 20, 30, 40, 50]
  filteredSum = 0
  skippedCount = 0
  for x : arr {
    if x == 30 {
      <: %"  skipping x={x}\n"
      skippedCount = skippedCount + 1
      continue
    }
    filteredSum = filteredSum + x
    <: %"  added x={x}, sum={filteredSum}\n"
  }
  <: %"  filtered_sum={filteredSum}, skipped={skippedCount}\n"

  # 10+20+40+50 = 120
  assert(filteredSum == 120 && skippedCount == 1)
  if filteredSum == 120 && skippedCount == 1 {
    <: "  PASS: continue in for loop\n"
  }
}

function TestContinueFilterPattern() {
  <: "\nTest continue filter pattern:\n"

  # Filter and transform
  items = [5, 15, 25, 35, 45, 55]
  resultSum = 0
  for item : items {
    # Skip if less than 30
    if item < 30 {
      <: %"  filtering out {item}\n"
      continue
    }
    # Process remaining
    resultSum = resultSum + item
    <: %"  processing {item}, sum={resultSum}\n"
  }
  <: %"  result_sum={resultSum}\n"

  # 35+45+55 = 135
  assert(resultSum == 135)
  if resultSum == 135 {
    <: "  PASS: continue filter pattern\n"
  }
}

function TestContinueAtEnd() {
  <: "\nTest continue at end of loop body:\n"

  # Continue at end (effectively same as normal end)
  i = 0
  count = 0
  while i < 3 {
    count = count + 1
    <: %"  iteration {count}\n"
    i = i + 1
    if i < 3 {
      continue
    }
  }
  <: %"  count={count}\n"

  assert(count == 3)
  if count == 3 {
    <: "  PASS: continue at end\n"
  }
}

<: "=== Continue Statement Tests ===\n"
TestContinueInWhile()
TestContinueSkipSpecific()
TestContinueInNestedWhile()
TestContinueVsBreak()
TestContinueInFor()
TestContinueFilterPattern()
TestContinueAtEnd()
<: "\n=== All Tests Completed ===\n"