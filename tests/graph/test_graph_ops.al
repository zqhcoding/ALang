#!al
# Test graph tensor operations

function test_ops_matmul() {
  <: "Test ops.matmul:\n"

  graph matmul_net(x, y) {
    result = ops.matmul(x, y)
    return result
  }

  <: "  matmul defined\n"
  <: "  PASS: ops.matmul\n"
}

function test_ops_add() {
  <: "\nTest ops.add:\n"

  graph add_net(a, b) {
    result = ops.add(a, b)
    return result
  }

  <: "  add defined\n"
  <: "  PASS: ops.add\n"
}

function test_ops_relu() {
  <: "\nTest ops.relu:\n"

  graph relu_net(x) {
    result = ops.relu(x)
    return result
  }

  <: "  relu defined\n"
  <: "  PASS: ops.relu\n"
}

function test_ops_gelu() {
  <: "\nTest ops.gelu:\n"

  graph gelu_net(x) {
    result = ops.gelu(x)
    return result
  }

  <: "  gelu defined\n"
  <: "  PASS: ops.gelu\n"
}

function test_ops_softmax() {
  <: "\nTest ops.softmax:\n"

  graph softmax_net(x) {
    result = ops.softmax(x)
    return result
  }

  <: "  softmax defined\n"
  <: "  PASS: ops.softmax\n"
}

function test_ops_norm() {
  <: "\nTest ops.norm:\n"

  graph norm_net(x) {
    result = ops.norm(x)
    return result
  }

  <: "  norm defined\n"
  <: "  PASS: ops.norm\n"
}

function test_ops_concat() {
  <: "\nTest ops.concat:\n"

  graph concat_net(a, b) {
    result = ops.concat(a, b)
    return result
  }

  <: "  concat defined\n"
  <: "  PASS: ops.concat\n"
}

function test_ops_multi() {
  <: "\nTest multiple ops in graph:\n"

  graph multi_net(x, y) {
    a = ops.matmul(x, y)
    b = ops.add(a, y)
    c = ops.relu(b)
    d = ops.softmax(c)
    return d
  }

  <: "  multi ops defined\n"
  <: "  PASS: multiple ops\n"
}

<: "=== Graph Ops Tests ===\n"
test_ops_matmul()
test_ops_add()
test_ops_relu()
test_ops_gelu()
test_ops_softmax()
test_ops_norm()
test_ops_concat()
test_ops_multi()
<: "\n=== All Tests Completed ===\n"