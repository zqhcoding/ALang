#!al
# RC: intrinsic object-building paths (split/join/slice/~arr/range) churn.
# These C++ paths manually balance GcRef/GcUnref around freshly-GcNew'd
# Object + child containers. A missing Unref here leaks one container per
# iteration and RSS grows unbounded, undetected by correctness asserts.
# NOTE: string receivers must be variables — literal receivers are broken by
# a parser bug (see reviews/issues/issue_0).

function BuildSplit(n) {
  i = 0
  while i < n {
    s = "a,b,c,d,e,f,g,h,i,j"
    parts = s.split(",")
    assert(parts.len == 10)
    j = 0
    while j < parts.len {
      _ = parts[j]
      j = j + 1
    }
    i = i + 1
  }
}

function BuildJoin(n) {
  i = 0
  while i < n {
    a = []
    j = 0
    while j < 20 {
      a.append("item_" + str(j))
      j = j + 1
    }
    s = a.join("-")
    assert(s.startsWith("item_0-item_1"))
    i = i + 1
  }
}

function BuildSlice(n) {
  i = 0
  while i < n {
    arr = []
    j = 0
    while j < 30 {
      arr.append(j)
      j = j + 1
    }
    s1 = arr.slice(2, 28)
    assert(s1.len == 26 && s1[0] == 2)
    s2 = arr.slice(0, 30, 3)
    assert(s2.len == 10)
    i = i + 1
  }
}

function BuildRange(n) {
  i = 0
  while i < n {
    r = range(50)
    assert(r.len == 50 && r[49] == 49)
    r2 = range(10, 40, 2)
    assert(r2.len == 15)
    i = i + 1
  }
}

function BuildNested(n) {
  i = 0
  while i < n {
    d = {}
    j = 0
    while j < 8 {
      d["k" + str(j)] = [j, str(j)]
      j = j + 1
    }
    assert(d.len == 8 && d["k3"][1] == "3")
    i = i + 1
  }
}

BuildSplit(15000)
BuildJoin(8000)
BuildSlice(8000)
BuildRange(8000)
BuildNested(8000)
<: "done\n"