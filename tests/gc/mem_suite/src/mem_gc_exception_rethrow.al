#!al
# GC: thrown exception values + rethrow — leak detection.
# Each throw GcNew's an ExceptionInfo holding the thrown value. If
# thrownValue_/ExceptionInfo tracing leaks, each throw/catch leaks the
# value AND the ExceptionInfo wrapper; RSS grows unbounded with iteration.
# Distinct from mem_exception_churn: adds bare rethrow propagation and
# thrown containers on the GC-managed heap across sweeps.

class Payload {
  id = 0
  label = ""
  items = void
}

function ThrowingFn(n) {
  if n % 3 == 0 {
    throw "string_error_" + str(n)
  } elif n % 3 == 1 {
    d = {"code": n, "msg": "dict_error_" + str(n)}
    throw d
  } else {
    p = Payload()
    p.id = n
    p.label = "payload_" + str(n)
    p.items = [n, n + 1, n + 2]
    throw p
  }
}

# rethrow layer: catch then bare `throw` re-propagates the same value
function Rethrow(n) {
  try {
    ThrowingFn(n)
  } catch e {
    throw
  }
}

caught = 0
i = 0
while i < 300000 {
  try {
    Rethrow(i)
    assert(false)
  } catch e {
    if type(e).name == "str" {
      assert(e.startsWith("string_error_"))
    } elif type(e).name == "dict" {
      assert(e["code"] == i)
    } else {
      assert(e.id == i && e.label.startsWith("payload_"))
    }
    caught = caught + 1
  }
  i = i + 1
}
assert(caught == 300000)
<: "done\n"