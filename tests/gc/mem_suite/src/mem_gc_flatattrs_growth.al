#!al
# GC: objects with many attributes (flatAttrs buffer growth) — leak detection.
# Each object grows its flatAttrs vector (declared attrs + dynamic attrs),
# forcing slab-routed buffer allocations. Dropping the object must release
# the buffer. A leak here grows RSS with iteration count; correctness
# asserts cannot detect it (the object is still alive in the loop).

class Fat {
  a = 0
  b = 0
  c = 0
  d = 0
  e = 0
  f = 0
  g = 0
  h = 0
  tag = ""
}

function BuildFat(n) {
  i = 0
  while i < n {
    f = Fat()
    f.a = i
    f.b = i + 1
    f.c = i + 2
    f.d = i + 3
    f.e = i + 4
    f.f = i + 5
    f.g = i + 6
    f.h = i + 7
    f.tag = "fat_" + str(i)
    # dynamic attrs grow flatAttrs beyond the declared ones
    f.dyn1 = [1, 2, 3]
    f.dyn2 = {"x": i}
    f.dyn3 = "s" + str(i)
    f.dyn4 = {i}
    assert(f.dyn1[2] == 3 && f.dyn2["x"] == i)
    # f dropped — flatAttrs buffer + dynamic values must be reclaimed
    i = i + 1
  }
}

BuildFat(20000)
<: "done\n"