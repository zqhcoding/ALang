#!al
# Test 'static' keyword modifier
# NOTE: This keyword is defined in lexer but NOT IMPLEMENTED
# This test is for SYNTAX PARSING only

function test_static_modifier() {
  <: "Test 'static' keyword modifier:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  # Attempt static function syntax
  static function helper() {
    return 42
  }

  result = helper()
  <: %"  static helper() = {result}\n"

  <: "  If this runs, syntax parsing works\n"
}

function test_static_in_class() {
  <: "\nTest static in class method:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  class Utils {
    static function get_constant() {
      return 100
    }

    function normal_method() {
      return 50
    }
  }

  <: %"  static method result = {Utils.get_constant()}\n"
  <: "  If this runs, syntax parsing works\n"
}

function test_static_variable() {
  <: "\nTest static variable declaration:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  static counter = 0

  function increment() {
    static counter = counter + 1
    return counter
  }

  <: %"  increment() = {increment()}\n"
  <: "  If this runs, syntax parsing works\n"
}

function test_mixed_static() {
  <: "\nTest mixed static/non-static:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  class MixedClass {
    static function static_func() {
      return "static"
    }

    function instance_func() {
      return "instance"
    }
  }

  <: %"  static: {MixedClass.static_func()}\n"
  <: %"  instance: {MixedClass().instance_func()}\n"
  <: "  If this runs, syntax parsing works\n"
}

<: "=== Static Keyword Tests (Syntax Parsing) ===\n"
<: "These tests verify syntax parsing for unimplemented modifier\n"
test_static_modifier()
test_static_in_class()
test_static_variable()
test_mixed_static()
<: "\n=== All Tests Completed ===\n"