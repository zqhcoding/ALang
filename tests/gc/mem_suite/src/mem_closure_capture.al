#!al
# GC: closure upvalue capture — captured GC objects released with the closure.
# A closure captures a large dict/array/object via upvalues; the capturing
# frame returns, so the upvalues close (heapValue copies). Dropping the closure
# must free the captured non-string GC objects. Regression coverage for the
# upvalue-tracing fix (closures keep captured objects alive during a sweep that
# fires while the closure still references them), plus the release side: once
# the closure is gone, its upvalues must be collected.

function MakeDictCapture(n) {
  d = {}
  j = 0
  while j < n {
    d["key_" + str(j)] = "val_" + str(j)
    j = j + 1
  }
  function Inner() { return d.len }
  return Inner
}

function MakeArrayCapture(n) {
  a = []
  j = 0
  while j < n {
    a.append(j)
    j = j + 1
  }
  function Inner() { return a[0] + a[n - 1] }
  return Inner
}

function MakeObjectCapture(n) {
  class Box {
    id = 0
    data = void
  }
  b = Box()
  b.id = n
  b.data = {"n": n}
  function Inner() { return b.id }
  return Inner
}

ok = 0
i = 0
while i < 2000 {
  f = MakeDictCapture(30)
  assert(f() == 30)
  # closure f dropped here — captured dict upvalue should be freed
  ok = ok + 1
  i = i + 1
}

i = 0
while i < 2000 {
  f = MakeArrayCapture(50)
  assert(f() == 49)
  ok = ok + 1
  i = i + 1
}

i = 0
while i < 2000 {
  f = MakeObjectCapture(i % 100)
  assert(f() == i % 100)
  ok = ok + 1
  i = i + 1
}

assert(ok == 6000)
<: "done\n"