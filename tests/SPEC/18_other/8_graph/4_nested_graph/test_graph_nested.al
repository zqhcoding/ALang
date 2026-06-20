#!al
# §18.8.4: nested graph
graph outer(x) {
  graph inner(y) {
    return y * 2
  }
  return inner(x)
}

graph deeply_nested(a) {
  graph mid(b) {
    graph inner(c) {
      return c + 1
    }
    return inner(b)
  }
  return mid(a)
}

# Verify parsing and compilation only
<: "PASS: §18.8.4 nested graph\n"
