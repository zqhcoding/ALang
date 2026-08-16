#!al
# Blue-team GC test: element reference-count churn on container clear /
# reassignment. Replacing/clearing elements must GcUnref the old element
# Slots (and drop string refs). ALANG_GC_THRESHOLD=1 forces Collect between
# operations; an unbalanced RC shows up as double-free or premature free.

function Churn(n) {
  junk = []
  for i : range(n) {
    junk.append({})
  }
}

# list element replacement / clear
function T1() {
  i = 0
  while i < 200 {
    lst = []
    for j : range(30) {
      lst.append([j, "s" + str(j)])
    }
    Churn(5)
    # reassign in place (Slot operator= GcUnrefs old element)
    for j : range(30) {
      lst[j] = {"new": j}
    }
    Churn(5)
    # clear() must release all elements
    lst.clear()
    Churn(5)
    if !(lst.len == 0) {
      <: "FAIL: list not cleared\n"
      exit(1)
    }
    i = i + 1
  }
}

# dict value replacement / delete
function T2() {
  i = 0
  while i < 200 {
    d = {}
    for j : range(30) {
      d["k" + str(j)] = [j, j + 1]
    }
    Churn(5)
    for j : range(30) {
      d["k" + str(j)] = "replaced-" + str(j)
    }
    Churn(5)
    # delete every key
    for j : range(30) {
      d.pop("k" + str(j))
    }
    Churn(5)
    if !(d.len == 0) {
      <: "FAIL: dict not emptied\n"
      exit(1)
    }
    i = i + 1
  }
}

# set add / remove churn
function T3() {
  i = 0
  while i < 200 {
    s = set()
    for j : range(30) {
      s.add(j)
    }
    Churn(5)
    for j : range(30) {
      if !s.contains(j) {
        <: "FAIL: set lost member " + str(j) + "\n"
        exit(1)
      }
      s.remove(j)
    }
    Churn(5)
    if !(s.len == 0) {
      <: "FAIL: set not emptied\n"
      exit(1)
    }
    i = i + 1
  }
}

# object attr reassignment churn
function T4() {
  class Box {
    payload = void
  }
  i = 0
  while i < 200 {
    b = Box()
    for j : range(30) {
      b.payload = ["p", j, "s" + str(j)]
      Churn(3)
    }
    Churn(5)
    i = i + 1
  }
}

T1()
T2()
T3()
T4()
<: "PASS: container clear/reassign RC churn\n"
exit(0)