#!al
# Test 'static' keyword modifier
# NOTE: This keyword is defined in lexer but NOT IMPLEMENTED
# This test is for SYNTAX PARSING only

function TestStaticModifier() {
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

function TestStaticInClass() {
  <: "\nTest static in class method:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  class Utils {
    static function GetConstant() {
      return 100
    }

    function NormalMethod() {
      return 50
    }
  }

  <: %"  static method result = {Utils.GetConstant()}\n"
  <: "  If this runs, syntax parsing works\n"
}

function TestStaticVariable() {
  <: "\nTest static variable declaration:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  static counter = 0

  function increment() {
    extern counter
    static counter = counter + 1
    return counter
  }

  <: %"  increment() = {increment()}\n"
  <: "  If this runs, syntax parsing works\n"
}

function TestMixedStatic() {
  <: "\nTest mixed static/non-static:\n"
  <: "  NOTE: This keyword is NOT IMPLEMENTED\n"

  class MixedClass {
    static function StaticFunc() {
      return "static"
    }

    function InstanceFunc() {
      return "instance"
    }
  }

  <: %"  static: {MixedClass.StaticFunc()}\n"
  <: %"  instance: {MixedClass().InstanceFunc()}\n"
  <: "  If this runs, syntax parsing works\n"
}

<: "=== Static Keyword Tests (Syntax Parsing) ===\n"
<: "These tests verify syntax parsing for unimplemented modifier\n"
TestStaticModifier()
TestStaticInClass()
TestStaticVariable()
TestMixedStatic()
<: "\n=== All Tests Completed ===\n"