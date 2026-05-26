#!al
# Test complex nested control flow combinations

function test_if_while_nested() {
  <: "Test if inside while inside if:\n"

  outer_val = 10
  if outer_val > 5 {
    i = 0
    while i < 3 {
      if i == 1 {
        <: f"    special case i=1\n"
      } else {
        <: f"    normal case i={i}\n"
      }
      i = i + 1
    }
  }
  <: "  PASS: if-while-if nesting\n"
}

function test_while_for_nested() {
  <: "\nTest while with for inside:\n"

  outer_count = 0
  iteration = 0
  while iteration < 3 {
    arr = [1, 2, 3]
    for x : arr {
      if x == 2 {
        <: f"    skipping x=2 in iteration {iteration}\n"
        continue
      }
      outer_count = outer_count + x
    }
    iteration = iteration + 1
  }
  <: f"  outer_count={outer_count}\n"

  # Each iteration: 1+3 = 4, total 3 iterations = 12
  assert(outer_count == 12)
  if outer_count == 12 {
    <: "  PASS: while-for nesting\n"
  }
}

function test_multi_level_break() {
  <: "\nTest multi-level break with flags:\n"

  found_target = false
  outer_pos = 0
  inner_pos = 0

  while outer_pos < 5 && not found_target {
    inner_pos = 0
    while inner_pos < 5 {
      target = outer_pos * 10 + inner_pos
      if target == 23 {
        found_target = true
        <: f"  found at outer={outer_pos}, inner={inner_pos}\n"
        break
      }
      inner_pos = inner_pos + 1
    }
    if not found_target {
      outer_pos = outer_pos + 1
    }
  }

  assert(found_target && outer_pos == 2 && inner_pos == 3)
  if found_target && outer_pos == 2 && inner_pos == 3 {
    <: "  PASS: multi-level break\n"
  }
}

function test_complex_break_continue() {
  <: "\nTest complex break/continue patterns:\n"

  result = 0
  skip_count = 0
  stop = false

  i = 0
  while i < 10 && not stop {
    if i % 3 == 0 {
      <: f"  skip i={i}\n"
      skip_count = skip_count + 1
      i = i + 1
      continue
    }

    result = result + i

    if result > 15 {
      <: f"  stop: result={result} > 15\n"
      stop = true
      break
    }

    <: f"  i={i}, result={result}\n"
    i = i + 1
  }

  <: f"  final result={result}, skipped={skip_count}\n"

  assert(result >= 15)
  if result >= 15 {
    <: "  PASS: complex break/continue\n"
  }
}

function test_all_controls_combined() {
  <: "\nTest all controls combined:\n"

  # Complex structure: if-elseif-while-for-break-continue
  mode = "process"

  assert(mode == "process")
  if mode == "process" {
    total = 0
    batches = [[1, 2, 3], [4, 5, 6], [7, 8, 9]]

    batch_idx = 0
    while batch_idx < 3 {
      batch = batches[batch_idx]
      for val : batch {
        if val == 5 {
          <: "    skipping 5\n"
          continue
        }
        if val == 8 {
          <: "    stopping at 8\n"
          break
        }
        total = total + val
        <: f"    added {val}, total={total}\n"
      }
      batch_idx = batch_idx + 1

      if batch_idx == 3 {
        <: "  completed all batches\n"
      } else if batch_idx == 2 {
        <: "  processed 2 batches\n"
      } else {
        <: f"  processing batch {batch_idx}\n"
      }
    }

    <: f"  final total={total}\n"

    assert(total == 1+2+3+4+6+7)
    if total == 1+2+3+4+6+7 {
      <: "  PASS: all controls combined\n"
    }
  } else {
    <: "  FAIL: wrong mode\n"
  }
}

function test_nested_with_pass() {
  <: "\nTest nested with pass statements:\n"

  i = 0
  while i < 3 {
    if i == 0 {
      pass  # First iteration, do nothing
    } else if i == 1 {
      <: "  second iteration\n"
    } else {
      {
        # Standalone block in iteration
        <: "  third iteration in block\n"
        pass
      }
    }
    i = i + 1
  }
  <: "  PASS: nested with pass\n"
}

function test_depth_five_nesting() {
  <: "\nTest 5-level deep nesting:\n"

  l1 = true
  if l1 {
    l2 = 2
    while l2 > 0 {
      l3 = true
      if l3 {
        l4 = [1, 2]
        for l5 : l4 {
          if l5 == 1 {
            <: f"      level 5: value 1\n"
          } else {
            <: f"      level 5: value 2\n"
          }
        }
      }
      l2 = l2 - 1
    }
  }
  <: "  PASS: 5-level nesting\n"
}

<: "=== Nested Control Flow Tests ===\n"
test_if_while_nested()
test_while_for_nested()
test_multi_level_break()
test_complex_break_continue()
test_all_controls_combined()
test_nested_with_pass()
test_depth_five_nesting()
<: "\n=== All Tests Completed ===\n"