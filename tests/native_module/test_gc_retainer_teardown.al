#!al
# GC regression: ClearCallResultRetainers() must run before ReleaseAll()
# in ~VM() to prevent stale GcHeader pointers in the retainer set.
#
# Background: Native function call results are retained in
# s_callResultRetainer (a thread-local set) to prevent GC from collecting
# them before the VM can move them into a Slot. On VM shutdown,
# ClearCallResultRetainers() must be called BEFORE ReleaseAll() frees all
# GC objects; otherwise the retainer set holds dangling GcHeader pointers
# that ASan / slab freelist checks flag as use-after-free.
#
# This test calls native functions that return GC-managed objects,
# exercises GC pressure, and verifies the objects survive. On program
# exit (VM shutdown), ClearCallResultRetainers prevents stale pointers.

import testNativeMod

function Check(name, cond) {
  if cond {
    <: "OK: " + name + "\n"
  } else {
    <: "FAIL: " + name + "\n"
    exit(1)
  }
}

function Churn(n) {
  junk = []
  for i : range(n) {
    junk.append({})
  }
}

# ---- Test 1: native function returning objects under GC pressure ----
i = 0
while i < 300 {
  obj = testNativeMod.make_object()
  Check("make_obj_" + str(i), obj.value == 42)
  # Allocate between calls — GC fires, must not collect the retained result
  Churn(5)
  i = i + 1
}
<: "OK: make_object survived 300 iterations\n"

# ---- Test 2: linked objects with cross-references ----
i = 0
while i < 200 {
  base = testNativeMod.make_object()
  linked = testNativeMod.make_linked_obj(base)
  Check("linked_" + str(i), linked.value == 99 && linked.ref.value == 42)
  Churn(5)
  i = i + 1
}
<: "OK: linked objects survived 200 iterations\n"

# ---- Test 3: native functions returning lists ----
i = 0
while i < 200 {
  bigList = testNativeMod.make_big_list(50)
  Check("big_list_" + str(i), bigList.len == 50 && bigList[0] == 0 && bigList[49] == 49)
  Churn(5)
  i = i + 1
}
<: "OK: make_big_list survived 200 iterations\n"

# ---- Test 4: native functions returning dicts ----
i = 0
while i < 200 {
  d = testNativeMod.make_dict(20)
  Check("dict_" + str(i), d.len == 20 && d["k0"] == 0 && d["k19"] == 190)
  Churn(5)
  i = i + 1
}
<: "OK: make_dict survived 200 iterations\n"

# ---- Test 5: native functions returning sets ----
i = 0
while i < 200 {
  s = testNativeMod.make_set(20)
  Check("set_" + str(i), s.len == 20 && s.contains(0) && s.contains(19))
  Churn(5)
  i = i + 1
}
<: "OK: make_set survived 200 iterations\n"

# ---- Test 6: interleaved native calls returning different types ----
i = 0
while i < 200 {
  obj = testNativeMod.make_object()
  list = testNativeMod.make_big_list(10)
  dict = testNativeMod.make_dict(10)
  set = testNativeMod.make_set(10)
  Check("mixed_" + str(i), obj.value == 42 && list.len == 10 && dict.len == 10 && set.len == 10)
  Churn(5)
  i = i + 1
}
<: "OK: interleaved native calls survived 200 iterations\n"

<: "PASS: callResult retainer teardown tests\n"
exit(0)
