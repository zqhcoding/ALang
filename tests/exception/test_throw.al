#!al
# Test throw statement

function TestThrowString() {
  <: "Test throw string:\n"

  try {
    throw "error message"
  } catch e {
    <: "  caught: "
    <: e
    <: "\n"
  }
}

function TestThrowInt() {
  <: "Test throw integer:\n"

  try {
    throw 42
  } catch e {
    <: "  caught int: "
    <: e
    <: "\n"
  }
}

function TestThrowExpression() {
  <: "Test throw expression:\n"

  try {
    throw %"invalid value: {5 + 3}"
  } catch e {
    <: "  caught: "
    <: e
    <: "\n"
  }
}

function TestThrowInLoop() {
  <: "Test throw in loop:\n"

  function FindItem(arr, target) {
    for x : arr {
      if x == target {
        return x
      }
    }
    throw "not found"
  }

  result = void
  try {
    result = FindItem([1, 2, 3], 5)
  } catch e {
    <: "  caught: "
    <: e
    <: "\n"
  }
}

function TestThrowInFunction() {
  <: "Test throw in nested function:\n"

  function inner() {
    throw "inner error"
  }

  function outer() {
    inner()
  }

  caught = "none"
  try {
    outer()
  } catch e {
    caught = e
  }
  <: "  caught: "
  <: caught
    <: "\n"
}

function TestThrowBool() {
  <: "Test throw boolean:\n"

  try {
    throw false
  } catch e {
    <: "  caught: "
    <: e
    <: "\n"
  }
}

<: "=== Throw Tests ===\n"
TestThrowString()
TestThrowInt()
TestThrowExpression()
TestThrowInLoop()
TestThrowInFunction()
TestThrowBool()
<: "\n=== All Throw Tests Completed ===\n"