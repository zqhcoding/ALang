#!al
# Test 'yield' keyword for generators
# NOTE: This keyword is defined in lexer but NOT IMPLEMENTED
# This test is for SYNTAX PARSING only

'''SKIP

function TestBasicYield() {
  <: "Test basic yield statement:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  # Attempt generator function syntax
  function SimpleGen() {
    yield 1
    yield 2
    yield 3
  }

  <: %"  generator function defined\n"
  <: "  If this runs, syntax parsing works\n"
}

function TestYieldInLoop() {
  <: "\nTest yield in loop:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  function RangeGen(start, end) {
    i = start
    while i < end {
      yield i
      i = i + 1
    }
  }

  <: %"  range_gen defined\n"
  <: "  If this runs, syntax parsing works\n"
}

function TestYieldWithCondition() {
  <: "\nTest yield with condition:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  function FilterGen(arr) {
    for x : arr {
      if x > 10 {
        yield x
      }
    }
  }

  <: %"  filter_gen defined\n"
  <: "  If this runs, syntax parsing works\n"
}

function TestYieldFrom() {
  <: "\nTest yield from expression:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  function DoubleYield(x) {
    yield x
    yield x * 2
  }

  <: %"  double_yield defined\n"
  <: "  If this runs, syntax parsing works\n"
}

function TestGeneratorConsumption() {
  <: "\nTest generator consumption pattern:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  function NumberGen() {
    yield 10
    yield 20
    yield 30
  }

  # Attempt iteration over generator
  gen = NumberGen()
  for value : gen {
    <: %"    yielded: {value}\n"
  }

  <: "  If this runs, syntax parsing works\n"
}

<: "=== Yield Keyword Tests (Syntax Parsing) ===\n"
<: "These tests verify syntax parsing for unimplemented generator keyword\n"
TestBasicYield()
TestYieldInLoop()
TestYieldWithCondition()
TestYieldFrom()
TestGeneratorConsumption()
<: "\n=== All Tests Completed ===\n"

'''