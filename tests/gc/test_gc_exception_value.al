#!al
# Blue-team GC test: exception values (thrown objects/containers) must
# survive GC. GcMarkRoots traces thrownValue_ and coroExceptionValue_.
# Under ALANG_GC_THRESHOLD=1, Collect fires during churn while a caught
# container value is still referenced by the catch handler.

function Churn(n) {
  junk = []
  for i : range(n) {
    junk.append([i, "s" + str(i)])
    if i % 1000 == 0 {
      junk = []
    }
  }
}

function ThrowContainer() {
  class Payload {
    data = ""
    list = void
  }
  p = Payload()
  p.data = "payload"
  p.list = [1, 2, 3]
  throw p
}

# 1. catch object value, keep using it after churn
i = 0
ok = true
while i < 150 {
  try {
    ThrowContainer()
    ok = false
  } catch e {
    if !(e.data == "payload" && e.list[2] == 3) {
      ok = false
    }
  }
  Churn(50)
  i = i + 1
}
if !ok {
  <: "FAIL: caught container corrupted across GC\n"
  exit(1)
}
<: "OK: caught object survives churn x150\n"

# 2. catch string value (interned + unique paths)
function ThrowStr() { throw "boom-" + str(123) }
i = 0
while i < 150 {
  try {
    ThrowStr()
    <: "FAIL: no throw\n"
    exit(1)
  } catch e {
    if !(e == "boom-123") {
      <: "FAIL: string value corrupted\n"
      exit(1)
    }
  }
  Churn(50)
  i = i + 1
}
<: "OK: caught string survives churn x150\n"

# 3. re-throw propagates the same value up one more level
function Outer() {
  try {
    ThrowContainer()
  } catch e {
    throw e
  }
}
try {
  Outer()
  <: "FAIL: no rethrow\n"
  exit(1)
} catch e2 {
  if !(e2.data == "payload" && e2.list[1] == 2) {
    <: "FAIL: rethrown container corrupted\n"
    exit(1)
  }
}
<: "OK: rethrown container intact\n"

<: "PASS: exception values survive GC\n"
exit(0)