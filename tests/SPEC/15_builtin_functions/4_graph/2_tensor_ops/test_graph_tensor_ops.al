#!al
# SPEC 15.4.2: tensor operations in graph
graph net(x, y) {
  z = ops.add(x, y)
  return z
}

graph chain(x) {
  a = ops.relu(x)
  b = ops.matmul(a, x)
  c = ops.gelu(b)
  return c
}

# Verify parsing and compilation only
<: "PASS: §15.4.2 graph tensor ops\n"
