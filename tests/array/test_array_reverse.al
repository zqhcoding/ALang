#!al
# Test array reverse via ~ operator and reversed for loop

function test_reverse_basic() {
  <: "Test ~arr basic reverse:\n"
  arr = [1, 2, 3, 4, 5]
  rev = ~arr
  <: %"  rev[0] = {rev[0]}\n"
  <: %"  rev[1] = {rev[1]}\n"
  <: %"  rev[2] = {rev[2]}\n"
  <: %"  rev[3] = {rev[3]}\n"
  <: %"  rev[4] = {rev[4]}\n"
  assert(rev[0] == 5 && rev[1] == 4 && rev[2] == 3 && rev[3] == 2 && rev[4] == 1)
  if rev[0] == 5 && rev[1] == 4 && rev[2] == 3 && rev[3] == 2 && rev[4] == 1 {
    <: "  PASS: basic reverse\n"
  }
}

function test_reverse_original_unchanged() {
  <: "\nTest original array unchanged after ~:\n"
  arr = [10, 20, 30]
  rev = ~arr
  <: %"  arr[0] = {arr[0]}\n"
  <: %"  arr[1] = {arr[1]}\n"
  <: %"  arr[2] = {arr[2]}\n"
  assert(arr[0] == 10 && arr[1] == 20 && arr[2] == 30 && arr.len == 3)
  if arr[0] == 10 && arr[1] == 20 && arr[2] == 30 && arr.len == 3 {
    <: "  PASS: original unchanged\n"
  }
}

function test_reverse_empty() {
  <: "\nTest reverse empty array:\n"
  arr = []
  rev = ~arr
  <: %"  rev.len = {rev.len}\n"
  assert(rev.len == 0)
  if rev.len == 0 {
    <: "  PASS: reverse empty\n"
  }
}

function test_reverse_single() {
  <: "\nTest reverse single element:\n"
  arr = [42]
  rev = ~arr
  <: %"  rev[0] = {rev[0]}\n"
  assert(rev[0] == 42 && rev.len == 1)
  if rev[0] == 42 && rev.len == 1 {
    <: "  PASS: reverse single element\n"
  }
}

function test_reverse_in_expression() {
  <: "\nTest reverse in expression:\n"
  arr = [1, 2]
  val = (~arr)[0]
  <: %"  (~arr)[0] = {val}\n"
  assert(val == 2)
  if val == 2 {
    <: "  PASS: reverse in expression\n"
  }
}

function test_for_reverse() {
  <: "\nTest for v : ~arr reversed iteration:\n"
  arr = [1, 2, 3, 4, 5]
  <: "  reversed:"
  for v : ~arr {
    <: %" {v}"
  }
  <: "\n"
  first = true
  for v : ~arr {
    if first {
      assert(v == 5)
      if v == 5 {
        <: "  PASS: reverse for starts with last element\n"
      }
      first = false
    }
  }
}

function test_for_reverse_count() {
  <: "\nTest reversed for count elements:\n"
  arr = [10, 20, 30, 40]
  count = 0
  sum = 0
  for v : ~arr {
    count = count + 1
    sum = sum + v
  }
  <: %"  count = {count}\n"
  <: %"  sum = {sum}\n"
  assert(count == 4 && sum == 100)
  if count == 4 && sum == 100 {
    <: "  PASS: reversed for count/sum\n"
  }
}

function test_for_reverse_empty() {
  <: "\nTest reversed for over empty array:\n"
  arr = []
  count = 0
  for v : ~arr {
    count = count + 1
  }
  <: %"  count = {count}\n"
  assert(count == 0)
  if count == 0 {
    <: "  PASS: reversed for over empty\n"
  }
}

function test_for_reverse_with_break() {
  <: "\nTest reversed for with break:\n"
  arr = [1, 2, 3, 4, 5]
  result = []
  for v : ~arr {
    if v == 3 {
      break
    }
    result += v
  }
  <: "  results after break:"
  for v : result {
    <: %" {v}"
  }
  <: "\n"
  assert(result.len == 2 && result[0] == 5 && result[1] == 4)
  if result.len == 2 && result[0] == 5 && result[1] == 4 {
    <: "  PASS: reversed for with break\n"
  }
}

function test_for_reverse_with_continue() {
  <: "\nTest reversed for with continue:\n"
  arr = [1, 2, 3, 4, 5]
  result = []
  for v : ~arr {
    if v == 3 {
      continue
    }
    result += v
  }
  <: "  results after continue:"
  for v : result {
    <: %" {v}"
  }
  <: "\n"
  assert(result.len == 4)
  if result.len == 4 {
    <: "  PASS: reversed for with continue\n"
  }
}

function test_reverse_twice() {
  <: "\nTest reverse twice returns original:\n"
  arr = [1, 2, 3]
  rev = ~arr
  revrev = ~rev
  <: %"  revrev[0] = {revrev[0]}\n"
  <: %"  revrev[1] = {revrev[1]}\n"
  <: %"  revrev[2] = {revrev[2]}\n"
  assert(revrev[0] == 1 && revrev[1] == 2 && revrev[2] == 3)
  if revrev[0] == 1 && revrev[1] == 2 && revrev[2] == 3 {
    <: "  PASS: double reverse\n"
  }
}

<: "=== Array Reverse Tests ===\n"
test_reverse_basic()
test_reverse_original_unchanged()
test_reverse_empty()
test_reverse_single()
test_reverse_in_expression()
test_for_reverse()
test_for_reverse_count()
test_for_reverse_empty()
test_for_reverse_with_break()
test_for_reverse_with_continue()
test_reverse_twice()
<: "\n=== All Tests Completed ===\n"
