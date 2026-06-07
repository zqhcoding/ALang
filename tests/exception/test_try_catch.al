#!al
# Test try/catch exception handling

function TestBasicTryCatch() {
  <: "Test basic try/catch:\n"

  # Basic try-catch: catch an explicit throw
  try {
    throw "hello"
  } catch e {
    <: "  caught: "
    <: e
    <: "\n"
  }
}

function TestBareCatch() {
  <: "Test bare catch (no variable):\n"

  try {
    throw "test error"
  } catch {
    <: "  caught without variable\n"
  }
}

function TestCatchRuntimeDivZero() {
  <: "Test catching division by zero:\n"

  try {
    x = 10 / 0
    <: "  should not reach here\n"
  } catch e {
    <: "  caught division error: "
    <: e
    <: "\n"
  }
}

function TestCatchRuntimeTypeError() {
  <: "Test catching type mismatch:\n"

  try {
    x = "hello" - 3
  } catch e {
    <: "  caught type error: "
    <: e
    <: "\n"
  }
}

function TestTryNoException() {
  <: "Test try block with no exception:\n"

  result = 0
  try {
    result = 42
  } catch e {
    result = -1
  }
  <: "  result = "
  <: result
  <: "\n"
}

function TestNestedTryCatch() {
  <: "Test nested try/catch:\n"

  outerResult = "none"
  innerResult = "none"
  try {
    try {
      throw "inner error"
    } catch e {
      innerResult = e
    }
    throw "outer error"
  } catch e {
    outerResult = e
  }
  <: "  inner: "
  <: innerResult
  <: "\n"
  <: "  outer: "
  <: outerResult
  <: "\n"
}

function TestExceptionInFunction() {
  <: "Test exception propagating through function:\n"

  function risky() {
    throw "function error"
  }

  caught = "none"
  try {
    risky()
  } catch e {
    caught = e
  }
  <: "  caught: "
  <: caught
  <: "\n"
}

function TestCatchDictKeyError() {
  <: "Test catching dict key not found:\n"

  d = dict("name", "alice", "age", 30)
  result = void
  try {
    result = d["missing_key"]
  } catch e {
    <: "  caught key error: "
    <: e
    <: "\n"
  }
}

function TestCatchArrayIndexError() {
  <: "Test catching array out of bounds:\n"

  arr = [1, 2, 3]
  result = void
  try {
    result = arr[10]
  } catch e {
    <: "  caught index error: "
    <: e
    <: "\n"
  }
}

<: "=== Try/Catch Tests ===\n"
TestBasicTryCatch()
TestBareCatch()
TestCatchRuntimeDivZero()
TestCatchRuntimeTypeError()
TestTryNoException()
TestNestedTryCatch()
TestExceptionInFunction()
TestCatchDictKeyError()
TestCatchArrayIndexError()
<: "\n=== All Try/Catch Tests Completed ===\n"