#!al
# SPEC 15.4.1: graph definition
graph simple_net(x) {
  y = x * 2
  return y
}

graph multi_param_net(a, b, c) {
  return a + b + c
}

graph identity(x) {
  return x
}

# Just verifying parsing works — no runtime execution of graph required
<: "PASS: §15.4.1 graph definition\n"
