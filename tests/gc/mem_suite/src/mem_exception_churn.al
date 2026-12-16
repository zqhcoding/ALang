#!al
# GC: exception churn — ExceptionInfo + thrown values reclaimed.
# try/catch in a loop throws strings, dicts, and class instances. Each throw
# builds a GcNew<ExceptionInfo> and stores the thrown value; after catch the
# ExceptionInfo and the thrown value must be collectable. Without correct
# thrownValue_/ExceptionInfo tracing, repeated throw/catch leaks.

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

caught = 0
i = 0
while i < 300000 {
  try {
    ThrowingFn(i)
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

# Exceptions propagating through nested calls
function Deep1(n) {
  function Deep2(m) {
    d = {"depth": m, "val": "deep_" + str(m)}
    throw d
  }
  Deep2(n)
}

nested = 0
i = 0
while i < 100000 {
  try {
    Deep1(i)
    assert(false)
  } catch e {
    assert(e["depth"] == i)
    nested = nested + 1
  }
  i = i + 1
}
assert(nested == 100000)

# Phase: coroutines catch raw thrown values (the catching coroutine keeps
# the value slot plus the recorded call chain on its frame). Churn over
# short-lived coroutines must reclaim both when the frame dies; a leak
# would keep every caught string and chain alive through the frame.
coCaught = 0
k = 0
while k < 20000 {
    h = co (function(n) {
        try {
            throw "co_raw_" + str(n)
        } catch e {
            _ = traceback(e)
        }
    })(k)
    _ = h.wait(5000)
    coCaught = coCaught + 1
    h = void
    k = k + 1
}
assert(coCaught == 20000)

<: "done\n"