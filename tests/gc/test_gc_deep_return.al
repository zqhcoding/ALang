#!al
# Blue-team GC test: objects/containers escaping through deep nested
# function returns must survive GC. Frames at [frameDepth_, size()) are
# stale and traced by GcMarkRoots; also verifies return-value rooting
# across many churn allocations in between.
# ALANG_GC_THRESHOLD=1 forces Collect frequently.

class Node {
  val = 0
  child = void
  name = ""
}

function Leaf(n) {
  nd = Node()
  nd.val = n
  nd.name = "leaf-" + str(n)
  return nd
}

function Level2(n) {
  nd = Leaf(n)
  nd.child = Leaf(n + 1)
  return nd
}

function Level3(n) {
  nd = Level2(n)
  nd.child.child = Leaf(n + 2)
  return nd
}

function Churn(n) {
  junk = []
  for i : range(n) {
    junk.append(str(i) + "x")
  }
}

# Build a forest of escaped nodes, churning between every call so a GC
# can fire while intermediate results are on the (possibly stale) stack.
forest = []
i = 0
while i < 300 {
  n = Level3(i)
  Churn(30)
  forest.append(n)
  i = i + 1
}

# Verify all nodes reachable after all churn.
j = 0
while j < 300 {
  n = forest[j]
  if !(n.val == j && n.child.val == j + 1 && n.child.child.val == j + 2) {
    <: "FAIL: escaped chain corrupted at " + str(j) + "\n"
    exit(1)
  }
  if !(n.name == "leaf-" + str(j)) {
    <: "FAIL: escaped name lost at " + str(j) + "\n"
    exit(1)
  }
  j = j + 1
}

<: "PASS: deep-escaped object chains survive GC (" + str(i) + ")\n"
exit(0)