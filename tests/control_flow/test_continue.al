#!al
# Test continue statement in loops

function test_continue_in_while() {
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

function test_continue_skip_specific() {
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

function test_continue_in_nested_while() {
  <: "\nTest continue in nested while:\n"

  # Continue in inner loop
  outer_sum = 0
  outer = 0
  while outer < 3 {
    inner_sum = 0
    inner = 0
    while inner < 5 {
      inner = inner + 1
      if inner == 3 {
        <: %"  inner continue at outer={outer}, inner={inner}\n"
        continue
      }
      inner_sum = inner_sum + inner
    }
    outer_sum = outer_sum + inner_sum
    <: %"  outer={outer}, inner_sum={inner_sum}\n"
    outer = outer + 1
  }
  <: %"  outer_sum={outer_sum}\n"

  # inner_sum = 1+2+4+5 = 12 each time, outer_sum = 12*3 = 36
  assert(outer_sum == 36)
  if outer_sum == 36 {
    <: "  PASS: continue in nested while\n"
  }
}

function test_continue_vs_break() {
  <: "\nTest continue vs break difference:\n"

  # Using continue - all iterations run
  cont_sum = 0
  i = 0
  while i < 5 {
    i = i + 1
    if i == 3 {
      continue
    }
    cont_sum = cont_sum + i
  }
  <: %"  continue: sum={cont_sum}\n"

  # Using break - stops at 3
  break_sum = 0
  j = 0
  while j < 5 {
    j = j + 1
    if j == 3 {
      break
    }
    break_sum = break_sum + j
  }
  <: %"  break: sum={break_sum}\n"

  # continue: 1+2+4+5 = 12
  # break: 1+2 = 3
  assert(cont_sum == 12 && break_sum == 3)
  if cont_sum == 12 && break_sum == 3 {
    <: "  PASS: continue vs break difference\n"
  }
}

function test_continue_in_for() {
  <: "\nTest continue in for loop:\n"

  arr = [10, 20, 30, 40, 50]
  filtered_sum = 0
  skipped_count = 0
  for x : arr {
    if x == 30 {
      <: %"  skipping x={x}\n"
      skipped_count = skipped_count + 1
      continue
    }
    filtered_sum = filtered_sum + x
    <: %"  added x={x}, sum={filtered_sum}\n"
  }
  <: %"  filtered_sum={filtered_sum}, skipped={skipped_count}\n"

  # 10+20+40+50 = 120
  assert(filtered_sum == 120 && skipped_count == 1)
  if filtered_sum == 120 && skipped_count == 1 {
    <: "  PASS: continue in for loop\n"
  }
}

function test_continue_filter_pattern() {
  <: "\nTest continue filter pattern:\n"

  # Filter and transform
  items = [5, 15, 25, 35, 45, 55]
  result_sum = 0
  for item : items {
    # Skip if less than 30
    if item < 30 {
      <: %"  filtering out {item}\n"
      continue
    }
    # Process remaining
    result_sum = result_sum + item
    <: %"  processing {item}, sum={result_sum}\n"
  }
  <: %"  result_sum={result_sum}\n"

  # 35+45+55 = 135
  assert(result_sum == 135)
  if result_sum == 135 {
    <: "  PASS: continue filter pattern\n"
  }
}

function test_continue_at_end() {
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
test_continue_in_while()
test_continue_skip_specific()
test_continue_in_nested_while()
test_continue_vs_break()
test_continue_in_for()
test_continue_filter_pattern()
test_continue_at_end()
<: "\n=== All Tests Completed ===\n"