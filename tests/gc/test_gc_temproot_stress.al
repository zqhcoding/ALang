#!al
# Regression: temp-root protection for intrinsics that build a container
# from a freshly-GcNew'd Object + a second GcNew<Container>.
#
# Background: GcMarkRoots clears all marks before tracing (so freshly
# allocated-but-unreachable objects are collected). An Object held only in
# a C++ local across the second GcNew (which can fire Collect) is freed
# mid-construction -> silent UAF (slab uses mmap, invisible to ASan) that
# corrupts arrayData/dictData/setData. The fix registers the Object as a
# temporary GC root the moment it exists.
#
# This test runs under ALANG_GC_THRESHOLD=1 (see .env), so Collect fires on
# every allocation and the UAF window is hit on every call. Without the
# temp-root fix, range()/slice/~arr corrupt their result Object and the
# assertions below fail or the process crashes.

function Check(name, cond) {
  if cond {
    <: "OK: " + name + "\n"
  } else {
    <: "FAIL: " + name + "\n"
    exit(1)
  }
}

# ---- list literal: int-mode and mixed ----
i = 0
while i < 300 {
  a = [1, 2, 3, 4, 5]
  b = [i, "x", a, 3.5]
  Check("list_lit_int_" + str(i), len(a) == 5 && a[2] == 3)
  Check("list_lit_mix_" + str(i), len(b) == 4 && b[0] == i)
  i = i + 1
}

# ---- set literal ----
i = 0
while i < 300 {
  s = {1, 2, 3, 4, 5}
  s2 = {i, "k", i}  # dedups i
  Check("set_lit_" + str(i), len(s) == 5 && len(s2) == 2)
  i = i + 1
}

# ---- dict literal with string values (DecRefChildStrings regression) ----
# The Object wrapper is RC-freed each iteration; its internal Dict is swept.
# Without DecRefChildStrings the "item_N" strings leak behind the
# refcount>0 keep-alive rule. Under THRESHOLD=1 every sweep runs.
i = 0
while i < 300 {
  d = {"label": "item_" + str(i % 50), "idx": i, "nest": {"k": "v" + str(i)}}
  Check("dict_lit_str_" + str(i), d["label"] == "item_" + str(i % 50))
  Check("dict_lit_nest_" + str(i), d["nest"]["k"] == "v" + str(i))
  i = i + 1
}

# ---- range(): positive step, step>1, negative step, empty ----
i = 0
while i < 300 {
  r = range(0, 10)
  r2 = range(0, 10, 2)
  r3 = range(10, 0, -1)
  r4 = range(5, 5)  # empty
  Check("range_" + str(i), len(r) == 10 && r[0] == 0 && r[9] == 9)
  Check("range_step_" + str(i), len(r2) == 5 && r2[0] == 0 && r2[4] == 8)
  Check("range_neg_" + str(i), len(r3) == 10 && r3[0] == 10 && r3[9] == 1)
  Check("range_empty_" + str(i), len(r4) == 0)
  i = i + 1
}

# ---- slice: positive step, negative step, full, empty ----
i = 0
while i < 300 {
  base = range(0, 20)
  s1 = base[2:10:2]
  s2 = base[18:0:-3]
  s3 = base[0:20]   # full copy
  s4 = base[5:5:1]  # empty
  Check("slice_pos_" + str(i), len(s1) == 4 && s1[0] == 2 && s1[3] == 8)
  Check("slice_neg_" + str(i), len(s2) == 6 && s2[0] == 18 && s2[5] == 3)
  Check("slice_full_" + str(i), len(s3) == 20 && s3[19] == 19)
  Check("slice_empty_" + str(i), len(s4) == 0)
  i = i + 1
}

# ---- ~arr (reverse): int-mode and slot-mode ----
i = 0
while i < 300 {
  intList = range(0, 8)
  rev1 = ~intList
  mixList = [1, "a", 2, "b", 3]
  rev2 = ~mixList
  Check("tilde_int_" + str(i), rev1[0] == 7 && rev1[7] == 0 && len(rev1) == 8)
  Check("tilde_mix_" + str(i), rev2[0] == 3 && rev2[4] == 1 && len(rev2) == 5)
  # ~ on a single-element list (edge)
  one = [42]
  rev3 = ~one
  Check("tilde_one_" + str(i), len(rev3) == 1 && rev3[0] == 42)
  i = i + 1
}

<: "done\n"
