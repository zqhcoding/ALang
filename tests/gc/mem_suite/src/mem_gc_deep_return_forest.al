#!al
# GC: deep nested returns + forest churn — leak detection.
# Builds deep return chains where each frame returns a container built in
# an inner function, plus a "forest" of sibling objects created during
# unwind. GcMarkRoots traces ALL call frames including stale ones; if a
# returned value were double-freed (stale frame still marking it) it would
# crash; if a frame slot never released its ref, RSS grows. Assertions guard
# premature free; the monitor guards leaks.

class Node {
  val = 0
  next = void
  children = void
}

function DeepBuild(depth) {
  if depth == 0 {
    n = Node()
    n.val = 0
    n.children = []
    return n
  }
  child = DeepBuild(depth - 1)
  n = Node()
  n.val = depth
  n.children = [child]
  # forest: transient siblings created during unwind
  j = 0
  while j < 5 {
    s = Node()
    s.val = j
    _ = s
    j = j + 1
  }
  return n
}

function VerifyTree(n, expectedDepth) {
  cur = n
  depth = 0
  while cur.children.len == 1 && depth < expectedDepth {
    cur = cur.children[0]
    depth = depth + 1
  }
  assert(depth == expectedDepth && cur.val == 0)
}

i = 0
while i < 8000 {
  root = DeepBuild(40)
  VerifyTree(root, 40)
  # root dropped — whole 40-deep chain + forests become unreachable
  i = i + 1
}
<: "done\n"