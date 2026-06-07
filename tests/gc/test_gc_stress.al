#!al
# Test: GC stress test — allocate many objects in loops
# Verifies that RC+GC doesn't crash under heavy allocation

function TestStressList() {
  i = 0
  while i < 200 {
    lst = [1, 2, 3, 4, 5]
    lst2 = [lst[0] * 2, lst[1] * 2, lst[2] * 2, lst[3] * 2, lst[4] * 2]
    i = i + 1
  }
  <: "  PASS: list stress (200 iterations)\n"
}

function TestStressDict() {
  i = 0
  while i < 200 {
    d = {"a": 1, "b": 2, "c": 3}
    d2 = d.keys()
    i = i + 1
  }
  <: "  PASS: dict stress (200 iterations)\n"
}

function TestStressSet() {
  i = 0
  while i < 200 {
    s = {1, 2, 3, 4, 5}
    s2 = s.toList()
    i = i + 1
  }
  <: "  PASS: set stress (200 iterations)\n"
}

function TestStressString() {
  i = 0
  while i < 200 {
    s = "hello world " + str(i)
    result = s.upper()
    i = i + 1
  }
  <: "  PASS: string stress (200 iterations)\n"
}

function TestStressObject() {
  class Item {
    x = 0
    y = 0
    name = ""
  }

  i = 0
  while i < 200 {
    obj = Item()
    obj.x = i
    obj.y = i * 2
    obj.name = "obj_" + str(i)
    val = obj.x + obj.y
    i = i + 1
  }
  <: "  PASS: object stress (200 iterations)\n"
}

<: "GC stress tests:\n"
TestStressList()
TestStressDict()
TestStressSet()
TestStressString()
TestStressObject()
<: "All GC stress tests passed.\n"
