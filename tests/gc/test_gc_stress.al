#!al
# Test: GC stress test — allocate many objects in loops
# Verifies that RC+GC doesn't crash under heavy allocation

function test_stress_list() {
  i = 0
  while i < 200 {
    lst = [1, 2, 3, 4, 5]
    lst2 = [lst[0] * 2, lst[1] * 2, lst[2] * 2, lst[3] * 2, lst[4] * 2]
    i = i + 1
  }
  <: "  PASS: list stress (200 iterations)\n"
}

function test_stress_dict() {
  i = 0
  while i < 200 {
    d = {"a": 1, "b": 2, "c": 3}
    d2 = d.keys()
    i = i + 1
  }
  <: "  PASS: dict stress (200 iterations)\n"
}

function test_stress_set() {
  i = 0
  while i < 200 {
    s = {1, 2, 3, 4, 5}
    s2 = s.to_list()
    i = i + 1
  }
  <: "  PASS: set stress (200 iterations)\n"
}

function test_stress_string() {
  i = 0
  while i < 200 {
    s = "hello world " + str(i)
    result = s.upper()
    i = i + 1
  }
  <: "  PASS: string stress (200 iterations)\n"
}

function test_stress_object() {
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
test_stress_list()
test_stress_dict()
test_stress_set()
test_stress_string()
test_stress_object()
<: "All GC stress tests passed.\n"
