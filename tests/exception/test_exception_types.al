#!al
# Test exception handling with various thrown types
# Currently supports: catch (var), bare catch, throw expr
# Type-specific catch, multiple catch, finally not yet supported

function TestCatchStringException() {
  <: "Test catching string exception:\n"

  try {
    throw "string error"
  } catch e {
    <: "  caught string: "
    <: e
    <: "\n"
  }
}

function TestCatchIntException() {
  <: "Test catching integer exception:\n"

  try {
    throw 404
  } catch e {
    <: "  caught int: "
    <: e
    <: "\n"
  }
}

function TestCatchBoolException() {
  <: "Test catching boolean exception:\n"

  try {
    throw false
  } catch e {
    <: "  caught bool: "
    <: e
    <: "\n"
  }
}

function TestExceptionWithCondition() {
  <: "Test exception with condition in catch:\n"

  try {
    throw "not found"
  } catch e {
    if e == "not found" {
      <: "  not found handler\n"
    } else {
      <: "  other error handler\n"
    }
  }
}

function TestExceptionValueComparison() {
  <: "Test comparing caught exception value:\n"

  result = "none"
  try {
    throw 42
  } catch e {
    if e == 42 {
      result = "matched"
    } else {
      result = "no match"
    }
  }
  <: "  result: "
  <: result
  <: "\n"
}

function TestCatchRuntimeVoidAccess() {
  <: "Test catching runtime error (uninitialized var):\n"

  try {
    x : int
    y = x + 1
  } catch e {
    <: "  caught: "
    <: e
    <: "\n"
  }
}

<: "=== Exception Type Tests ===\n"
TestCatchStringException()
TestCatchIntException()
TestCatchBoolException()
TestExceptionWithCondition()
TestExceptionValueComparison()
TestCatchRuntimeVoidAccess()
<: "\n=== All Exception Type Tests Completed ===\n"