#!al
# Test 'inline' keyword modifier
# NOTE: This keyword is defined in lexer but NOT IMPLEMENTED
# This test is for SYNTAX PARSING only

function TestInlineModifier() {
  <: "Test 'inline' keyword modifier:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  # Attempt inline function syntax
  inline function FastAdd(a, b) {
    return a + b
  }

  result = FastAdd(10, 20)
  <: %"  inline fast_add(10, 20) = {result}\n"

  <: "  If this runs, syntax parsing works\n"
}

function TestInlineWithKeyword() {
  <: "\nTest inline with func keyword:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  inline func quickMult(x, y) {
    return x * y
  }

  <: %"  inline quick_mult(5, 6) = {quickMult(5, 6)}\n"
  <: "  If this runs, syntax parsing works\n"
}

function TestInlineNested() {
  <: "\nTest inline nested function:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  function outer(val) {
    inline function inner() {
      return val * 2
    }
    return inner()
  }

  <: %"  outer(10) with inline inner = {outer(10)}\n"
  <: "  If this runs, syntax parsing works\n"
}

function TestInlineInClass() {
  <: "\nTest inline in class method:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  class FastOps {
    inline function compute(x) {
      return x + 100
    }
  }

  ops = FastOps()
  <: %"  ops.compute(10) = {ops.compute(10)}\n"
  <: "  If this runs, syntax parsing works\n"
}

<: "=== Inline Keyword Tests (Syntax Parsing) ===\n"
<: "These tests verify syntax parsing for unimplemented modifier\n"
TestInlineModifier()
TestInlineWithKeyword()
TestInlineNested()
TestInlineInClass()
<: "\n=== All Tests Completed ===\n"