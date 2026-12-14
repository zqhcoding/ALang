#!al
# Loop variable capture semantics under per-iteration element bindings
# (block scoping): each for-in iteration owns a fresh binding, closures created
# in an iteration share that iteration's binding, and the element name dies at loop
# exit. The while counter keeps the classic shared-slot behavior (plain
# function local).

function TestClosurePerIteration() {
  <: "Test closure per-iteration capture:\n"

  fns = []
  for i : [0, 1, 2, 3, 4] {
    fns.append(function() { return i })
    <: %"  in loop: i = {i}\n"
  }

  out = []
  for fn : fns {
    out.append(fn())
  }
  <: %"  deferred calls: {out}\n"
  assert(out.len == 5 && out[0] == 0 && out[1] == 1 && out[2] == 2 && out[3] == 3 && out[4] == 4,
        "closures created in each iteration see that iteration's value, got " + str(out))
  <: "  PASS: per-iteration closure capture\n"
}

function TestNestedLoopClosure() {
  <: "\nTest nested loop closure capture:\n"

  fns = []
  for i : [0, 1] {
    for j : [0, 1, 2] {
      fns.append(function() { return i * 10 + j })
    }
  }

  out = []
  for fn : fns {
    out.append(fn())
  }
  assert(out.len == 6 && out[0] == 0 && out[1] == 1 && out[2] == 2 && out[3] == 10 && out[4] == 11 && out[5] == 12,
        "nested closures capture their own iteration pair, got " + str(out))
  <: "  PASS: nested per-iteration capture\n"
}

function TestWhileSharedCounter() {
  <: "\nTest while counter capture (shared slot):\n"

  fns = []
  n = 0
  while n < 3 {
    fns.append(function() { return n })
    n = n + 1
  }
  out = []
  for fn : fns {
    out.append(fn())
  }
  assert(out.len == 3 && out[0] == 3 && out[1] == 3 && out[2] == 3,
        "while counter is a plain function local (shared slot), got " + str(out))
  <: "  PASS: while counter shared capture\n"
}

function TestSameIterationMutationVisible() {
  <: "\nTest same-iteration mutation visibility:\n"

  fns = []
  for x : [1, 2, 3] {
    fns.append(function() { return x })
    x = x + 5
  }
  out = []
  for fn : fns {
    out.append(fn())
  }
  assert(out.len == 3 && out[0] == 6 && out[1] == 7 && out[2] == 8,
        "closures share their iteration's binding (later writes in the same iteration are visible), got " + str(out))
  <: "  PASS: same-iteration mutation visible\n"
}

<: "=== Loop Variable Capture Tests ===\n"
TestClosurePerIteration()
TestNestedLoopClosure()
TestWhileSharedCounter()
TestSameIterationMutationVisible()
<: "\n=== All Tests Completed ===\n"
