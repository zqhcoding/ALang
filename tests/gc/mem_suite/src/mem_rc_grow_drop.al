#!al
# RC: container growth then drop — arrays/dicts/sets that expand repeatedly
# (forcing slab block allocations and hash-table rehashes), then are dropped.
# The grow-then-drop cycle must release both the container and its contents
# without leaking slab blocks or hash buckets.

ok = 0

# Array: append many elements then drop
i = 0
while i < 5000 {
  arr = []
  j = 0
  while j < 200 {
    arr.append(j)
    j = j + 1
  }
  assert(arr.len == 200 && arr[199] == 199)
  ok = ok + 1
  i = i + 1
}

# Dict: insert many keys then drop
i = 0
while i < 3000 {
  d = {}
  j = 0
  while j < 100 {
    d["key_" + str(j)] = j
    j = j + 1
  }
  assert(d.len == 100 && d["key_99"] == 99)
  ok = ok + 1
  i = i + 1
}

# Set: add many members then drop
i = 0
while i < 3000 {
  s = {0}
  j = 0
  while j < 100 {
    s.add(j)
    j = j + 1
  }
  assert(s.len == 100)
  ok = ok + 1
  i = i + 1
}

# Nested: grow inner then outer, drop outer
i = 0
while i < 2000 {
  outer = []
  j = 0
  while j < 20 {
    inner = []
    k = 0
    while k < 50 {
      inner.append(k * k)
      k = k + 1
    }
    outer.append(inner)
    j = j + 1
  }
  assert(outer.len == 20 && outer[19][49] == 2401)
  ok = ok + 1
  i = i + 1
}

assert(ok == 13000)
<: "done\n"