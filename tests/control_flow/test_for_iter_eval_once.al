#!al
# Guard: `for x : <expr>` must evaluate the iterator expression exactly ONCE
# (one-time snapshot semantics, like Python / C++ range-for / JS for-of).
#
# Regression context: CompileFor used to inline the iterator expression twice
# per iteration (condition `<expr>.len` + element load `<expr>[idx]`), so a
# side-effecting iterator ran 2N+1 times, and mutating bodies over native
# iterators (fs.listDir + fs.remove) silently skipped entries. See
# tests/gc/test_gc_for_over_native_temp.al for the native-call repro.

# T1: plain function call iterator — exactly one call, all elements visited
calls = 0
function MakeList() {
  extern calls
  calls = calls + 1
  return [1, 2, 3, 4, 5]
}
sum1 = 0
for x : MakeList() {
  sum1 = sum1 + x
}
assert(calls == 1)
assert(sum1 == 15)

# T2: method call iterator (attribute chain) — one call
methodCalls = 0
class Box {
  function Items() {
    extern methodCalls
    methodCalls = methodCalls + 1
    return [10, 20, 30]
  }
}
b = Box()
sum2 = 0
for v : b.Items() {
  sum2 = sum2 + v
}
assert(methodCalls == 1)
assert(sum2 == 60)

# T3: subscript iterator with side-effecting index expression — evaluated once
idxCalls = 0
function Idx() {
  extern idxCalls
  idxCalls = idxCalls + 1
  return 1
}
matrix = [[1, 2], [3, 4]]
sum3 = 0
for m : matrix[Idx()] {
  sum3 = sum3 + m
}
assert(idxCalls == 1)
assert(sum3 == 7)

# T4: reversed iteration over a call — one call, correct order
revCalls = 0
function Rev() {
  extern revCalls
  revCalls = revCalls + 1
  return [1, 2, 3]
}
acc = 0
for w : ~Rev() {
  acc = acc * 10 + w
}
assert(revCalls == 1)
assert(acc == 321)

# T5: inline literal iterator (materialized once, not rebuilt per iteration)
sum5 = 0
for z : [1, 2, 3, 4] {
  sum5 = sum5 + z
}
assert(sum5 == 10)

# T6: body may mutate the SAME list through an alias — .len is re-read from
# the snapshot object every iteration, so mutation stays visible
G = [1, 2, 3, 4, 5]
function GetG() {
  return G
}
visited = 0
for n : GetG() {
  visited = visited + 1
  if visited < 3 {
    G.pop()
  }
}
assert(visited == 3)
assert(G.len == 3)

# T7: nested loops reusing the same element name stay independent
total = 0
for n : [1, 2] {
  for n : [10, 20, 30] {
    total = total + n
  }
}
assert(total == 120)

# T8: nested loops where the inner iterator is a side-effecting call
innerCalls = 0
function Inner() {
  extern innerCalls
  innerCalls = innerCalls + 1
  return [7, 8]
}
pairs = 0
for a : [0, 0] {
  for c : Inner() {
    pairs = pairs + 1
  }
}
assert(innerCalls == 2)
assert(pairs == 4)

# T9: break/continue work in call-iterator loops
seen = 0
for k : MakeList() {
  if k == 3 {
    continue
  }
  if k == 5 {
    break
  }
  seen = seen + 1
}
assert(seen == 3)

# T10: throwing iterator expression propagates and is evaluated once
throwCalls = 0
function Boom() {
  extern throwCalls
  throwCalls = throwCalls + 1
  throw "boom"
}
caught = ""
try {
  for q : Boom() {
    caught = "unreachable"
  }
} catch e {
  caught = e
}
assert(throwCalls == 1)
assert(caught == "boom")

# T11: call iterator at module (top-level) scope
topCalls = 0
function TopList() {
  extern topCalls
  topCalls = topCalls + 1
  return [2, 4, 6]
}
topSum = 0
for t : TopList() {
  topSum = topSum + t
}
assert(topCalls == 1)
assert(topSum == 12)

# T12: `~` in for-loops is compile-time sugar — the loop indexes the ORIGINAL
# object with a descending counter (no reversed copy is materialized), so body
# mutations through aliases hit the iterated sequence itself. A frozen copy
# would read 30,20,10; live descending indexing reads 30,20,2010.
M = [10, 20, 30]
function GetM() {
  return M
}
seen3 = []
for t : ~GetM() {
  seen3.append(t)
  M[0] = M[0] + 1000
}
assert(seen3.len == 3)
assert(seen3[0] == 30 && seen3[1] == 20)
assert(seen3[2] == 2010)

<: "PASS: for-loop iterator evaluate-once guards"
