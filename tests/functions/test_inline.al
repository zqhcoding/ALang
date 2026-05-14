#!al
# Test 'inline' keyword modifier
# NOTE: This keyword is defined in lexer but NOT IMPLEMENTED
# This test is for SYNTAX PARSING only

function test_inline_modifier() {
  <: "Test 'inline' keyword modifier:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  # Attempt inline function syntax
  inline function fast_add(a, b) {
    return a + b
  }

  result = fast_add(10, 20)
  <: f"  inline fast_add(10, 20) = {result}\n"

  <: "  If this runs, syntax parsing works\n"
}

function test_inline_with_keyword() {
  <: "\nTest inline with func keyword:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  inline func quick_mult(x, y) {
    return x * y
  }

  <: f"  inline quick_mult(5, 6) = {quick_mult(5, 6)}\n"
  <: "  If this runs, syntax parsing works\n"
}

function test_inline_nested() {
  <: "\nTest inline nested function:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  function outer(val) {
    inline function inner() {
      return val * 2
    }
    return inner()
  }

  <: f"  outer(10) with inline inner = {outer(10)}\n"
  <: "  If this runs, syntax parsing works\n"
}

function test_inline_in_class() {
  <: "\nTest inline in class method:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  class FastOps {
    inline function compute(x) {
      return x + 100
    }
  }

  ops = FastOps()
  <: f"  ops.compute(10) = {ops.compute(10)}\n"
  <: "  If this runs, syntax parsing works\n"
}

<: "=== Inline Keyword Tests (Syntax Parsing) ===\n"
<: "These tests verify syntax parsing for unimplemented modifier\n"
test_inline_modifier()
test_inline_with_keyword()
test_inline_nested()
test_inline_in_class()
<: "\n=== All Tests Completed ===\n"