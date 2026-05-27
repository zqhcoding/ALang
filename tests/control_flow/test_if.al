#!al
# Test if/else/if-else chain control flow

function test_single_if() {
  <: "Test single if:\n"

  # Simple if
  x = 10
  assert(x > 5)
  if x > 5 {
    <: "  PASS: x > 5 is true\n"
  }

  # If with false condition
  y = 3
  if y > 5 {
    <: "  FAIL: should not execute\n"
  }
  <: "  PASS: skipped false condition\n"

  # If with expression condition
  assert(5 + 5 == 10)
  if 5 + 5 == 10 {
    <: "  PASS: expression condition works\n"
  }
}

function test_if_else() {
  <: "\nTest if-else:\n"

  # Basic if-else (true branch)
  a = 10
  assert(a > 5)
  if a > 5 {
    <: "  PASS: true branch taken\n"
  } else {
    <: "  FAIL: should not reach else\n"
  }

  # Basic if-else (false branch)
  b = 3
  if b > 5 {
    <: "  FAIL: should not reach if\n"
  } else {
    <: "  PASS: else branch taken\n"
  }

  # If-else with complex condition
  c = 50
  assert(c > 10 && c < 100)
  if c > 10 && c < 100 {
    <: "  PASS: complex true condition\n"
  } else {
    <: "  FAIL: should not reach else\n"
  }
}

function test_if_elseif_else() {
  <: "\nTest if-elseif-else chain:\n"

  # Multiple elseif branches
  grade = 85

  if grade >= 90 {
    <: "  Grade: A\n"
  } else if grade >= 80 {
    <: "  Grade: B\n"
    <: "  PASS: second branch taken\n"
  } else if grade >= 70 {
    <: "  Grade: C\n"
  } else {
    <: "  Grade: F\n"
  }

  # Testing all branches
  val = 50

  if val == 100 {
    <: "  branch 100\n"
  } else if val == 50 {
    <: "  PASS: branch 50 taken\n"
  } else if val == 25 {
    <: "  branch 25\n"
  } else {
    <: "  default branch\n"
  }

  # Testing else branch
  num = 75

  if num == 10 {
    <: "  branch 10\n"
  } else if num == 20 {
    <: "  branch 20\n"
  } else if num == 30 {
    <: "  branch 30\n"
  } else {
    <: "  PASS: else branch taken\n"
  }
}

function test_nested_if() {
  <: "\nTest nested if:\n"

  # Nested if in if
  x = 10
  y = 5

  assert(x > 5)
  if x > 5 {
    assert(y > 3)
    if y > 3 {
      <: "  PASS: nested if in if\n"
    }
  }

  # Nested if-else
  a = 15
  b = 20

  assert(a > 10)
  if a > 10 {
    assert(b > 15)
    if b > 15 {
      <: "  PASS: nested if-else true\n"
    } else {
      <: "  FAIL: should not reach else\n"
    }
  }

  # Three level nesting
  level1 = true
  level2 = true
  level3 = true

  assert(level1)
  if level1 {
    assert(level2)
    if level2 {
      assert(level3)
      if level3 {
        <: "  PASS: three level nesting\n"
      }
    }
  }
}

function test_if_in_loop() {
  <: "\nTest if inside loop:\n"

  count = 0
  i = 0
  while i < 10 {
    if i % 2 == 0 {  # Even numbers
      count = count + 1
    }
    i = i + 1
  }
  <: %"  even count in 0..9: {count}\n"

  assert(count == 5)
  if count == 5 {
    <: "  PASS: if in loop works\n"
  }
}

function test_empty_if_block() {
  <: "\nTest empty if block:\n"

  # Empty if body (should be valid)
  x = 10
  if x > 5 {
    pass
  }
  <: "  PASS: empty if block handled\n"

  # Empty else body
  y = 5
  if y > 10 {
    <: "  FAIL: should not execute\n"
  } else {
    pass
  }
  <: "  PASS: empty else block handled\n"
}

<: "=== If Control Flow Tests ===\n"
test_single_if()
test_if_else()
test_if_elseif_else()
test_nested_if()
test_if_in_loop()
test_empty_if_block()
<: "\n=== All Tests Completed ===\n"