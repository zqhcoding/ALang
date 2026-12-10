#!al
# Test complex nested control flow combinations

function TestIfWhileNested() {
  <: "Test if inside while inside if:\n"

  outerVal = 10
  if outerVal > 5 {
    i = 0
    while i < 3 {
      if i == 1 {
        <: %"    special case i=1\n"
      } else {
        <: %"    normal case i={i}\n"
      }
      i = i + 1
    }
  }
  <: "  PASS: if-while-if nesting\n"
}

function TestWhileForNested() {
  <: "\nTest while with for inside:\n"

  outerCount = 0
  iteration = 0
  arr = void
  while iteration < 3 {
    arr = [1, 2, 3]
    for x : arr {
      if x == 2 {
        <: %"    skipping x=2 in iteration {iteration}\n"
        continue
      }
      outerCount = outerCount + x
    }
    iteration = iteration + 1
  }
  <: %"  outer_count={outerCount}\n"

  # Each iteration: 1+3 = 4, total 3 iterations = 12
  assert(outerCount == 12)
  if outerCount == 12 {
    <: "  PASS: while-for nesting\n"
  }
}

function TestMultiLevelBreak() {
  <: "\nTest multi-level break with flags:\n"

  foundTarget = false
  outerPos = 0
  innerPos = 0

  while outerPos < 5 && not foundTarget {
    innerPos = 0
    while innerPos < 5 {
      target = outerPos * 10 + innerPos
      if target == 23 {
        foundTarget = true
        <: %"  found at outer={outerPos}, inner={innerPos}\n"
        break
      }
      innerPos = innerPos + 1
    }
    if not foundTarget {
      outerPos = outerPos + 1
    }
  }

  assert(foundTarget && outerPos == 2 && innerPos == 3)
  if foundTarget && outerPos == 2 && innerPos == 3 {
    <: "  PASS: multi-level break\n"
  }
}

function TestComplexBreakContinue() {
  <: "\nTest complex break/continue patterns:\n"

  result = 0
  skipCount = 0
  stop = false

  i = 0
  while i < 10 && not stop {
    if i % 3 == 0 {
      <: %"  skip i={i}\n"
      skipCount = skipCount + 1
      i = i + 1
      continue
    }

    result = result + i

    if result > 15 {
      <: %"  stop: result={result} > 15\n"
      stop = true
      break
    }

    <: %"  i={i}, result={result}\n"
    i = i + 1
  }

  <: %"  final result={result}, skipped={skipCount}\n"

  assert(result >= 15)
  if result >= 15 {
    <: "  PASS: complex break/continue\n"
  }
}

function TestAllControlsCombined() {
  <: "\nTest all controls combined:\n"

  # Complex structure: if-elseif-while-for-break-continue
  mode = "process"

  assert(mode == "process")
  if mode == "process" {
    total = 0
    batches = [[1, 2, 3], [4, 5, 6], [7, 8, 9]]

    batchIdx = 0
    while batchIdx < 3 {
      batch = batches[batchIdx]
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
        <: %"    added {val}, total={total}\n"
      }
      batchIdx = batchIdx + 1

      if batchIdx == 3 {
        <: "  completed all batches\n"
      } else if batchIdx == 2 {
        <: "  processed 2 batches\n"
      } else {
        <: %"  processing batch {batchIdx}\n"
      }
    }

    <: %"  final total={total}\n"

    assert(total == 1+2+3+4+6+7)
    if total == 1+2+3+4+6+7 {
      <: "  PASS: all controls combined\n"
    }
  } else {
    <: "  FAIL: wrong mode\n"
  }
}

function TestNestedWithPass() {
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

function TestDepthFiveNesting() {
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
            <: %"      level 5: value 1\n"
          } else {
            <: %"      level 5: value 2\n"
          }
        }
      }
      l2 = l2 - 1
    }
  }
  <: "  PASS: 5-level nesting\n"
}

<: "=== Nested Control Flow Tests ===\n"
TestIfWhileNested()
TestWhileForNested()
TestMultiLevelBreak()
TestComplexBreakContinue()
TestAllControlsCombined()
TestNestedWithPass()
TestDepthFiveNesting()
<: "\n=== All Tests Completed ===\n"