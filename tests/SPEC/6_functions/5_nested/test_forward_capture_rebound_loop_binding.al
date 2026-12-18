#!al
# A closure created BEFORE the statement that binds the name (forward-local
# capture) in a loop body whose name an earlier loop body already bound must
# still read its own iteration's value after the defining frame exits. The
# forward capture has no slot at closure-compile time; once the later
# assignment creates the binding, the capture record resolves to that slot
# and the back-edge per-iteration close isolates iterations (SPEC 3.4 "block
# bindings captured by a closure stay alive with the closure").
#
# Observed before the fix: the record stayed a runtime name lookup, the
# search resolved to the earlier loop's dead pool slot (cleared at that
# loop's exit), and the closure read void - "TypeError: expected object slot
# for LoadAttr, got: void".
#
# Expected: every closure sees its own iteration's final value; plain reads
# and method calls on the captured binding both work.

class Box {
  n = 0
  function Init(n) {
    this.n = n
    return this
  }
  function Check(x) {
    return x >= this.n ? "ok" : "bad"
  }
}

function BuildReaders() {
  fns = []
  for i : range(3) {
    b = Box().Init(i)
    if b.n < 0 {
      print("never")
    }
  }
  for i : range(3) {
    fns.append(function () {
      return b.n
    })
    b = Box().Init(i + 10)
  }
  return fns
}

function BuildCheckers() {
  fns = []
  for i : range(3) {
    b = Box().Init(i)
    if b.n < 0 {
      print("never")
    }
  }
  for i : range(3) {
    fns.append(function (x) {
      return b.Check(x)
    })
    b = Box().Init(i + 10)
  }
  return fns
}

readers = BuildReaders()
for k : range(3) {
  r = readers[k]()
  assert(r == 10 + k, "reader " + str(k) + " must see its own iteration's value, got: " + str(r))
}

checkers = BuildCheckers()
for k : range(3) {
  r = checkers[k](2)
  assert(r == "bad", "checker " + str(k) + " must see its own iteration's value, got: " + str(r))
}

<: "PASS: forward-captured re-bound loop body binding"
