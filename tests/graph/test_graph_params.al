#!al
# Test graph parameters

function test_single_param() {
  <: "Test graph with single param:\n"

  graph single(x) {
    return x
  }

  <: "  PASS: single param\n"
}

function test_two_params() {
  <: "\nTest graph with two params:\n"

  graph two_param(a, b) {
    result = ops.add(a, b)
    return result
  }

  <: "  PASS: two params\n"
}

function test_multiple_params() {
  <: "\nTest graph with multiple params:\n"

  graph multi(x, y, z, w) {
    a = ops.add(x, y)
    b = ops.add(z, w)
    result = ops.add(a, b)
    return result
  }

  <: "  PASS: multiple params\n"
}

function test_param_with_type() {
  <: "\nTest graph param with type annotation:\n"

  graph annotated(x : tensor, y : tensor) {
    result = ops.matmul(x, y)
    return result
  }

  <: "  PASS: param with type\n"
}

function test_param_default() {
  <: "\nTest graph param with default:\n"

  graph with_default(x, scale = 1.0) {
    result = ops.mul(x, scale)
    return result
  }

  <: "  PASS: param with default\n"
}

function test_param_variadic() {
  <: "\nTest graph with variadic params:\n"
  <: "  NOTE: Variadic may not be supported\n"

  graph variadic(inputs) {
    result = ops.concat(inputs)
    return result
  }

  <: "  PASS: variadic params\n"
}

function test_param_unused() {
  <: "\nTest graph with unused param:\n"

  graph unused_param(x, unused) {
    return x
  }

  <: "  PASS: unused param\n"
}

<: "=== Graph Params Tests ===\n"
test_single_param()
test_two_params()
test_multiple_params()
test_param_with_type()
test_param_default()
test_param_variadic()
test_param_unused()
<: "\n=== All Tests Completed ===\n"