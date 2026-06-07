#!al
# Test multi-catch and type-specific catch

function TestTypeSpecificStrCatch() {
  try {
    throw "string error"
  } catch e : str {
    assert(type(e) == type(""))
  } catch e : int {
    assert(false)
  }
}

function TestTypeSpecificIntCatch() {
  try {
    throw 42
  } catch e : str {
    assert(false)
  } catch e : int {
    assert(type(e) == type(0))
  }
}

function TestTypeSpecificFallback() {
  try {
    throw false
  } catch e : str {
    assert(false)
  } catch e : int {
    assert(false)
  } catch e {
    assert(type(e) == type(false))
  }
}

function TestMultiCatchWithFinally() {
  result = ""
  try {
    throw "err"
  } catch e : str {
    result = result + "str"
  } catch e : int {
    result = result + "int"
  } finally {
    result = result + "_finally"
  }
  assert(result == "str_finally")
}

function TestMultiCatchIntThenFinally() {
  result = ""
  try {
    throw 99
  } catch e : str {
    result = result + "str"
  } catch e : int {
    result = result + "int"
  } finally {
    result = result + "_finally"
  }
  assert(result == "int_finally")
}

function TestUncaughtWithFinallyPropagates() {
  result = ""
  try {
    try {
      throw "inner"
    } catch e : int {
      result = result + "int"
    } finally {
      result = result + "_finally"
    }
  } catch e {
    result = result + "_outer"
  }
  assert(result == "_finally_outer")
}

function TestBareRethrow() {
  result = ""
  try {
    try {
      throw "deep"
    } catch e {
      throw
    }
  } catch e {
    result = e
  }
  assert(result == "deep")
}

function TestRethrowInFinally() {
  result = ""
  try {
    try {
      throw "err"
    } finally {
      result = result + "cleanup"
    }
  } catch e {
    result = result + "_caught"
  }
  assert(result == "cleanup_caught")
}

TestTypeSpecificStrCatch()
TestTypeSpecificIntCatch()
TestTypeSpecificFallback()
TestMultiCatchWithFinally()
TestMultiCatchIntThenFinally()
TestUncaughtWithFinallyPropagates()
TestBareRethrow()
TestRethrowInFinally()

<: "All multi-catch tests passed!\n"
