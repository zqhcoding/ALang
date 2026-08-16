#!al
# Blue-team GC test: objects with many attributes (flatAttrs vector growth
# through the slab-routed SlabAlloc buffer pooling) under forced GC, plus
# dynamic attribute addition/removal. ALANG_GC_THRESHOLD=1.

function BuildFatObject(k) {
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
  f = Fat()
  f.a = k
  f.b = k + 1
  f.c = k + 2
  f.d = k + 3
  f.e = k + 4
  f.f = k + 5
  f.g = k + 6
  f.h = k + 7
  f.tag = "fat-" + str(k)
  # dynamic attrs beyond the declared ones -> flatAttrs growth
  f.dyn1 = [1, 2, 3]
  f.dyn2 = {"x": k}
  f.dyn3 = "s" + str(k)
  return f
}

function Churn(n) {
  junk = []
  for i : range(n) {
    junk.append({})
  }
}

keep = []
i = 0
while i < 400 {
  o = BuildFatObject(i)
  Churn(10)
  keep.append(o)
  i = i + 1
}

j = 0
while j < 400 {
  o = keep[j]
  if !(o.a == j && o.h == j + 7) {
    <: "FAIL: flat attr corrupted at " + str(j) + "\n"
    exit(1)
  }
  if !(o.dyn1[2] == 3 && o.dyn2["x"] == j && o.dyn3 == "s" + str(j)) {
    <: "FAIL: dynamic attr corrupted at " + str(j) + "\n"
    exit(1)
  }
  j = j + 1
}

<: "PASS: many-attr objects survive GC (" + str(i) + ")\n"
exit(0)