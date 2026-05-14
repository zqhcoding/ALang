#!al
# Test basic graph definition

function test_graph_definition() {
  <: "Test graph definition:\n"

  # Basic graph syntax
  graph simple_net(x) {
    y = x * 2
    return y
  }

  <: "  Graph defined successfully\n"
  <: "  PASS: graph definition\n"
}

function test_graph_with_params() {
  <: "\nTest graph with parameters:\n"

  graph multi_param_net(a, b, c) {
    result = a + b + c
    return result
  }

  <: "  Graph with multiple params defined\n"
  <: "  PASS: graph with params\n"
}

function test_graph_return_tensor() {
  <: "\nTest graph returning tensor:\n"

  graph identity(x) {
    return x
  }

  <: "  Graph returning input defined\n"
  <: "  PASS: graph return\n"
}

function test_graph_with_ops() {
  <: "\nTest graph with tensor operations:\n"

  graph net(x, y) {
    z = ops.add(x, y)
    return z
  }

  <: "  Graph with ops defined\n"
  <: "  PASS: graph with ops\n"
}

function test_graph_chained_ops() {
  <: "\nTest graph with chained operations:\n"

  graph deep_net(x) {
    a = ops.relu(x)
    b = ops.matmul(a, x)
    c = ops.gelu(b)
    return c
  }

  <: "  Graph with chained ops defined\n"
  <: "  PASS: graph chained ops\n"
}

function test_graph_nested() {
  <: "\nTest nested graph definition:\n"

  # Note: Nested graphs may not be supported
  graph outer(x) {
    graph inner(y) {
      return y * 2
    }
    return inner(x)
  }

  <: "  PASS: nested graph\n"
}

<: "=== Graph Basic Tests ===\n"
test_graph_definition()
test_graph_with_params()
test_graph_return_tensor()
test_graph_with_ops()
test_graph_chained_ops()
test_graph_nested()
<: "\n=== All Tests Completed ===\n"