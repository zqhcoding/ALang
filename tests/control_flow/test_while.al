#!al
# Test while loop control flow

function test_basic_while() {
  <: "Test basic while loop:\n"

  # Simple counting loop
  i = 0
  while i < 5 {
    <: %"  i = {i}\n"
    i = i + 1
  }
  <: %"  final i = {i}\n"

  assert(i == 5)
  if i == 5 {
    <: "  PASS: basic while loop\n"
  }
}

function test_while_false_condition() {
  <: "\nTest while with false condition:\n"

  # Condition false from start
  count = 0
  x = 100
  while x < 10 {
    count = count + 1
    x = x - 1
  }
  <: %"  count after false condition: {count}\n"

  assert(count == 0)
  if count == 0 {
    <: "  PASS: while with false condition skipped\n"
  }
}

function test_while_with_accumulator() {
  <: "\nTest while with accumulator:\n"

  # Sum with while
  sum = 0
  n = 1
  while n <= 10 {
    sum = sum + n
    n = n + 1
  }
  <: %"  sum of 1..10 = {sum}\n"

  assert(sum == 55)
  if sum == 55 {
    <: "  PASS: while accumulator\n"
  }

  # Product with while
  product = 1
  m = 1
  while m <= 5 {
    product = product * m
    m = m + 1
  }
  <: %"  product of 1..5 = {product}\n"

  assert(product == 120)
  if product == 120 {
    <: "  PASS: while product accumulator\n"
  }
}

function test_nested_while() {
  <: "\nTest nested while loops:\n"

  # Simple nesting
  outer = 0
  while outer < 3 {
    inner = 0
    while inner < 2 {
      <: %"  outer={outer}, inner={inner}\n"
      inner = inner + 1
    }
    outer = outer + 1
  }
  <: %"  final outer={outer}\n"

  assert(outer == 3)
  if outer == 3 {
    <: "  PASS: nested while\n"
  }

  # Nested with accumulation
  total = 0
  i = 1
  while i <= 3 {
    j = 1
    while j <= 3 {
      total = total + i * j
      j = j + 1
    }
    i = i + 1
  }
  <: %"  nested accumulation total = {total}\n"

  # Expected: 1*1+1*2+1*3 + 2*1+2*2+2*3 + 3*1+3*2+3*3 = 6+12+18 = 36
  assert(total == 36)
  if total == 36 {
    <: "  PASS: nested while accumulation\n"
  }
}

function test_while_with_complex_condition() {
  <: "\nTest while with complex condition:\n"

  # Multiple conditions with &&/||
  x = 10
  y = 0
  while x > 0 && y < 5 {
    <: %"  x={x}, y={y}\n"
    x = x - 2
    y = y + 1
  }
  <: %"  final x={x}, y={y}\n"

  assert(y == 5)
  if y == 5 {
    <: "  PASS: while with && condition\n"
  }

  # Negation in condition
  z = 10
  while not (z == 0) {
    z = z - 2
  }
  <: %"  final z={z}\n"

  assert(z == 0)
  if z == 0 {
    <: "  PASS: while with not condition\n"
  }
}

function test_while_early_exit() {
  <: "\nTest while early exit via condition:\n"

  # Exit when target found
  target = 7
  found = false
  n = 0
  while n < 20 && not found {
    if n == target {
      found = true
    }
    n = n + 1
  }
  <: %"  found at n={n-1}\n"

  assert(found)
  if found {
    <: "  PASS: while early exit\n"
  }
}

function test_infinite_while_break() {
  <: "\nTest while with manual exit:\n"

  # Would be infinite without manual change
  counter = 0
  stop = false
  while not stop {
    counter = counter + 1
    if counter >= 5 {
      stop = true
    }
  }
  <: %"  counter after stop: {counter}\n"

  assert(counter == 5)
  if counter == 5 {
    <: "  PASS: while with manual exit\n"
  }
}

<: "=== While Loop Tests ===\n"
test_basic_while()
test_while_false_condition()
test_while_with_accumulator()
test_nested_while()
test_while_with_complex_condition()
test_while_early_exit()
test_infinite_while_break()
<: "\n=== All Tests Completed ===\n"