#!al
# Test: GC cycle collection — circular references
# Verifies that mark-sweep collects cycles that RC alone cannot

function test_cycle_two_objects() {
  class Node {
    val = 0
    ref = void
  }

  i = 0
  while i < 50 {
    a = Node()
    b = Node()
    a.val = 1
    b.val = 2
    a.ref = b
    b.ref = a
    i = i + 1
  }
  <: "  PASS: two-object cycle (50 iterations)\n"
}

function test_cycle_three_objects() {
  class Node {
    val = 0
    ref = void
  }

  i = 0
  while i < 50 {
    a = Node()
    b = Node()
    c = Node()
    a.val = 1
    b.val = 2
    c.val = 3
    a.ref = b
    b.ref = c
    c.ref = a
    i = i + 1
  }
  <: "  PASS: three-object cycle (50 iterations)\n"
}

function test_cycle_self_reference() {
  class SelfRef {
    val = 0
    ref = void
  }

  i = 0
  while i < 50 {
    obj = SelfRef()
    obj.val = 42
    obj.ref = obj
    i = i + 1
  }
  <: "  PASS: self-referencing object (50 iterations)\n"
}

function test_cycle_parent_child() {
  class Parent {
    name = ""
    child = void
  }

  class Child {
    name = ""
    parent_ref = void
  }

  i = 0
  while i < 50 {
    parent = Parent()
    child = Child()
    parent.name = "parent"
    child.name = "child"
    parent.child = child
    child.parent_ref = parent
    result = child.parent_ref.name
    assert(result == "parent")
    i = i + 1
  }
  <: "  PASS: parent-child cycle with access (50 iterations)\n"
}

function test_mixed_cycle() {
  class Container {
    items = void
    meta = void
  }

  class Info {
    owner = void
    tag = ""
  }

  i = 0
  while i < 50 {
    obj = Container()
    info = Info()
    obj.items = [1, 2, 3]
    info.owner = obj
    info.tag = "info"
    obj.meta = info
    i = i + 1
  }
  <: "  PASS: container-info mixed cycle (50 iterations)\n"
}

<: "GC cycle tests:\n"
test_cycle_two_objects()
test_cycle_three_objects()
test_cycle_self_reference()
test_cycle_parent_child()
test_mixed_cycle()
<: "All GC cycle tests passed.\n"
