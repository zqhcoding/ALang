#!al
# Test basic graph definition

function TestGraphDefinition() {
  <: "Test graph definition:\n"

  # Basic graph syntax
  graph simpleNet(x) {
    y = x * 2
    return y
  }

  <: "  Graph defined successfully\n"
  <: "  PASS: graph definition\n"
}

function TestGraphWithParams() {
  <: "\nTest graph with parameters:\n"

  graph multiParamNet(a, b, c) {
    result = a + b + c
    return result
  }

  <: "  Graph with multiple params defined\n"
  <: "  PASS: graph with params\n"
}

function TestGraphReturnTensor() {
  <: "\nTest graph returning tensor:\n"

  graph identity(x) {
    return x
  }

  <: "  Graph returning input defined\n"
  <: "  PASS: graph return\n"
}

function TestGraphWithOps() {
  <: "\nTest graph with tensor operations:\n"

  graph net(x, y) {
    z = ops.add(x, y)
    return z
  }

  <: "  Graph with ops defined\n"
  <: "  PASS: graph with ops\n"
}

function TestGraphChainedOps() {
  <: "\nTest graph with chained operations:\n"

  graph deepNet(x) {
    a = ops.relu(x)
    b = ops.matmul(a, x)
    c = ops.gelu(b)
    return c
  }

  <: "  Graph with chained ops defined\n"
  <: "  PASS: graph chained ops\n"
}

function TestGraphNested() {
  <: "\nTest nested graph definition:\n"

  # Nested graph definitions are rejected at compile time now: the graph
  # executor crashes on nested calls (the nested context is never wired),
  # so both the definition and the graph-to-graph call get guiding compile
  # errors. The subprocess-level guard pinning those errors lives in
  # tests/graph/test_graph_nested_reject.al.
  <: "  SKIP: nested graphs are rejected at compile time\n"
}

<: "=== Graph Basic Tests ===\n"
TestGraphDefinition()
TestGraphWithParams()
TestGraphReturnTensor()
TestGraphWithOps()
TestGraphChainedOps()
TestGraphNested()
<: "\n=== All Tests Completed ===\n"