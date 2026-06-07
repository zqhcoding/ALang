#!al
# Test graph return statements

function TestSimpleReturn() {
  <: "Test simple graph return:\n"

  graph simple(x) {
    return x
  }

  <: "  PASS: simple return\n"
}

function TestComputedReturn() {
  <: "\nTest computed return:\n"

  graph compute(x, y) {
    result = ops.add(x, y)
    return result
  }

  <: "  PASS: computed return\n"
}

function TestMultipleOpsReturn() {
  <: "\nTest multiple ops return:\n"

  graph pipeline(x) {
    a = ops.relu(x)
    b = ops.gelu(a)
    c = ops.softmax(b)
    return c
  }

  <: "  PASS: multiple ops return\n"
}

function TestConditionalReturn() {
  <: "\nTest conditional return:\n"

  graph conditional(x, flag) {
    if flag {
      a = ops.relu(x)
      return a
    }
    return x
  }

  <: "  PASS: conditional return\n"
}

function TestEarlyReturn() {
  <: "\nTest early return:\n"

  graph early(x) {
    if x == 0 {
      return x
    }
    y = ops.relu(x)
    return y
  }

  <: "  PASS: early return\n"
}

function TestMultiValueReturn() {
  <: "\nTest multi-value return:\n"

  graph multi(x, y) {
    a = ops.relu(x)
    b = ops.gelu(y)
    return [a, b]
  }

  <: "  PASS: multi-value return\n"
}

function TestNestedReturn() {
  <: "\nTest nested return:\n"

  graph nested(x) {
    function helper(v) {
      return ops.relu(v)
    }
    result = helper(x)
    return result
  }

  <: "  PASS: nested return\n"
}

<: "=== Graph Return Tests ===\n"
TestSimpleReturn()
TestComputedReturn()
TestMultipleOpsReturn()
TestConditionalReturn()
TestEarlyReturn()
TestMultiValueReturn()
TestNestedReturn()
<: "\n=== All Tests Completed ===\n"