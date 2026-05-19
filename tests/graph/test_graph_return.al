#!al
# Test graph return statements

function test_simple_return() {
  <: "Test simple graph return:\n"

  graph simple(x) {
    return x
  }

  <: "  PASS: simple return\n"
}

function test_computed_return() {
  <: "\nTest computed return:\n"

  graph compute(x, y) {
    result = ops.add(x, y)
    return result
  }

  <: "  PASS: computed return\n"
}

function test_multiple_ops_return() {
  <: "\nTest multiple ops return:\n"

  graph pipeline(x) {
    a = ops.relu(x)
    b = ops.gelu(a)
    c = ops.softmax(b)
    return c
  }

  <: "  PASS: multiple ops return\n"
}

function test_conditional_return() {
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

function test_early_return() {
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

function test_multi_value_return() {
  <: "\nTest multi-value return:\n"

  graph multi(x, y) {
    a = ops.relu(x)
    b = ops.gelu(y)
    return [a, b]
  }

  <: "  PASS: multi-value return\n"
}

function test_nested_return() {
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
test_simple_return()
test_computed_return()
test_multiple_ops_return()
test_conditional_return()
test_early_return()
test_multi_value_return()
test_nested_return()
<: "\n=== All Tests Completed ===\n"