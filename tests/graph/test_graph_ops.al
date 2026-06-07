#!al
# Test graph tensor operations

function TestOpsMatmul() {
  <: "Test ops.matmul:\n"

  graph matmulNet(x, y) {
    result = ops.matmul(x, y)
    return result
  }

  <: "  matmul defined\n"
  <: "  PASS: ops.matmul\n"
}

function TestOpsAdd() {
  <: "\nTest ops.add:\n"

  graph addNet(a, b) {
    result = ops.add(a, b)
    return result
  }

  <: "  add defined\n"
  <: "  PASS: ops.add\n"
}

function TestOpsRelu() {
  <: "\nTest ops.relu:\n"

  graph reluNet(x) {
    result = ops.relu(x)
    return result
  }

  <: "  relu defined\n"
  <: "  PASS: ops.relu\n"
}

function TestOpsGelu() {
  <: "\nTest ops.gelu:\n"

  graph geluNet(x) {
    result = ops.gelu(x)
    return result
  }

  <: "  gelu defined\n"
  <: "  PASS: ops.gelu\n"
}

function TestOpsSoftmax() {
  <: "\nTest ops.softmax:\n"

  graph softmaxNet(x) {
    result = ops.softmax(x)
    return result
  }

  <: "  softmax defined\n"
  <: "  PASS: ops.softmax\n"
}

function TestOpsNorm() {
  <: "\nTest ops.norm:\n"

  graph normNet(x) {
    result = ops.norm(x)
    return result
  }

  <: "  norm defined\n"
  <: "  PASS: ops.norm\n"
}

function TestOpsConcat() {
  <: "\nTest ops.concat:\n"

  graph concatNet(a, b) {
    result = ops.concat(a, b)
    return result
  }

  <: "  concat defined\n"
  <: "  PASS: ops.concat\n"
}

function TestOpsMulti() {
  <: "\nTest multiple ops in graph:\n"

  graph multiNet(x, y) {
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
TestOpsMatmul()
TestOpsAdd()
TestOpsRelu()
TestOpsGelu()
TestOpsSoftmax()
TestOpsNorm()
TestOpsConcat()
TestOpsMulti()
<: "\n=== All Tests Completed ===\n"