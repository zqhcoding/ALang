#!al
# Test 'yield' keyword for generators
# NOTE: This keyword is defined in lexer but NOT IMPLEMENTED
# This test is for SYNTAX PARSING only

'''SKIP

function test_basic_yield() {
  <: "Test basic yield statement:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  # Attempt generator function syntax
  function simple_gen() {
    yield 1
    yield 2
    yield 3
  }

  <: f"  generator function defined\n"
  <: "  If this runs, syntax parsing works\n"
}

function test_yield_in_loop() {
  <: "\nTest yield in loop:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  function range_gen(start, end) {
    i = start
    while i < end {
      yield i
      i = i + 1
    }
  }

  <: f"  range_gen defined\n"
  <: "  If this runs, syntax parsing works\n"
}

function test_yield_with_condition() {
  <: "\nTest yield with condition:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  function filter_gen(arr) {
    for x : arr {
      if x > 10 {
        yield x
      }
    }
  }

  <: f"  filter_gen defined\n"
  <: "  If this runs, syntax parsing works\n"
}

function test_yield_from() {
  <: "\nTest yield from expression:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  function double_yield(x) {
    yield x
    yield x * 2
  }

  <: f"  double_yield defined\n"
  <: "  If this runs, syntax parsing works\n"
}

function test_generator_consumption() {
  <: "\nTest generator consumption pattern:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  function number_gen() {
    yield 10
    yield 20
    yield 30
  }

  # Attempt iteration over generator
  gen = number_gen()
  for value : gen {
    <: f"    yielded: {value}\n"
  }

  <: "  If this runs, syntax parsing works\n"
}

<: "=== Yield Keyword Tests (Syntax Parsing) ===\n"
<: "These tests verify syntax parsing for unimplemented generator keyword\n"
test_basic_yield()
test_yield_in_loop()
test_yield_with_condition()
test_yield_from()
test_generator_consumption()
<: "\n=== All Tests Completed ===\n"

'''