#!al
# Test multi-catch and type-specific catch

function test_type_specific_str_catch() {
  try {
    throw "string error"
  } catch e : str {
    assert(type(e) == type(""))
  } catch e : int {
    assert(false)
  }
}

function test_type_specific_int_catch() {
  try {
    throw 42
  } catch e : str {
    assert(false)
  } catch e : int {
    assert(type(e) == type(0))
  }
}

function test_type_specific_fallback() {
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

function test_multi_catch_with_finally() {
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

function test_multi_catch_int_then_finally() {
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

function test_uncaught_with_finally_propagates() {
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

function test_bare_rethrow() {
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

function test_rethrow_in_finally() {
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

test_type_specific_str_catch()
test_type_specific_int_catch()
test_type_specific_fallback()
test_multi_catch_with_finally()
test_multi_catch_int_then_finally()
test_uncaught_with_finally_propagates()
test_bare_rethrow()
test_rethrow_in_finally()

<: "All multi-catch tests passed!\n"
