#!al
# Test: local variable shadowing (Python model — default create local, extern modifies outer)

# 1. Basic shadow: inner function creates local with same name as outer
function Outer() {
  msg = "outer"

  function Inner() {
    msg = "inner"
    return msg
  }

  innerResult = Inner()
  assert(innerResult == "inner")
  assert(msg == "outer")
  <: "PASS: basic shadow — inner local does not modify outer\n"
}

# 2. Multiple shadow levels
function Leveled() {
  top = "top"

  function Mid() {
    mid = "mid"

    function Inner() {
      inner = "inner"
      top = "shadow_top"
      mid = "shadow_mid"
      return inner
    }

    innerResult = Inner()
    assert(innerResult == "inner")
    assert(mid == "mid")
    return innerResult
  }

  Mid()
  assert(top == "top")
  <: "PASS: multi-level shadow — each level creates local\n"
}

# 3. AugAssign on a local slot works; the outer variable is untouched
# (augassign targeting the OUTER name without extern is a compile error,
# pinned in tests/SPEC/6_functions/7_extern/1_scope/test_shadow_augassign_global.al)
function AugShadow() {
  count = 10

  function Step() {
    count = 0
    count += 5
    return count
  }

  result = Step()
  assert(result == 5)  # count is a local slot after the write-first assignment
  assert(count == 10)
  <: "PASS: augassign shadow — count={count}\n"
}

# 4. Shadow then extern in same function
function Mixed() {
  x = 0

  function Worker() {
    # First write creates local shadow
    x = 1
    assert(x == 1)

    # Second write still uses local
    x = x + 1
    assert(x == 2)
  }

  Worker()
  assert(x == 0)  # outer unchanged
  <: "PASS: mixed — local writes stay local\n"
}

# 5. Read auto-resolves, write needs extern
function ReadWrite() {
  name = "original"

  function Reader() {
    <: name  # reads from outer, no extern needed
    return name
  }

  assert(Reader() == "original")

  function Writer() {
    extern name
    name = "modified"
  }

  Writer()
  assert(name == "modified")
  <: "PASS: read auto-upvalues, write needs extern\n"
}

# 6. Shadowing with numeric types
function NumShadow() {
  val = 100

  function Inner() {
    val = 200
    val = val * 2
    return val
  }

  result = Inner()
  assert(result == 400)
  assert(val == 100)
  <: "PASS: num shadow — outer val={val}, inner result={result}\n"
}

Outer()
Leveled()
AugShadow()
NumShadow()
Mixed()
ReadWrite()

<: "\n=== All Local Shadow Tests Completed ===\n"
