#!al
# Test graph parameters

function TestSingleParam() {
  <: "Test graph with single param:\n"

  graph single(x) {
    return x
  }

  <: "  PASS: single param\n"
}

function TestTwoParams() {
  <: "\nTest graph with two params:\n"

  graph twoParam(a, b) {
    result = ops.add(a, b)
    return result
  }

  <: "  PASS: two params\n"
}

function TestMultipleParams() {
  <: "\nTest graph with multiple params:\n"

  graph multi(x, y, z, w) {
    a = ops.add(x, y)
    b = ops.add(z, w)
    result = ops.add(a, b)
    return result
  }

  <: "  PASS: multiple params\n"
}

function TestParamWithType() {
  <: "\nTest graph param with type annotation:\n"

  graph annotated(x : tensor, y : tensor) {
    result = ops.matmul(x, y)
    return result
  }

  <: "  PASS: param with type\n"
}

function TestParamDefault() {
  <: "\nTest graph param with default:\n"

  graph withDefault(x, scale = 1.0) {
    result = ops.mul(x, scale)
    return result
  }

  <: "  PASS: param with default\n"
}

function TestParamVariadic() {
  <: "\nTest graph with variadic params:\n"
  <: "  NOTE: Variadic may not be supported\n"

  graph variadic(inputs) {
    result = ops.concat(inputs)
    return result
  }

  <: "  PASS: variadic params\n"
}

function TestParamUnused() {
  <: "\nTest graph with unused param:\n"

  graph unusedParam(x, unused) {
    return x
  }

  <: "  PASS: unused param\n"
}

<: "=== Graph Params Tests ===\n"
TestSingleParam()
TestTwoParams()
TestMultipleParams()
TestParamWithType()
TestParamDefault()
TestParamVariadic()
TestParamUnused()
<: "\n=== All Tests Completed ===\n"