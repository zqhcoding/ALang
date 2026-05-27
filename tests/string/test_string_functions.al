#!al
# Test strings as function parameters and return values

function test_string_param() {
  <: "Test string as parameter:\n"

  function greet(name) {
    <: %"  Hello, {name}!\n"
  }

  greet("Alice")
  greet("Bob")

  <: "  PASS: string parameter\n"
}

function test_string_return() {
  <: "\nTest string return value:\n"

  function make_msg(prefix, content) {
    return prefix + ": " + content
  }

  msg = make_msg("Error", "not found")
  <: %"  \"{msg}\"\n"

  assert(msg == "Error: not found")
  if msg == "Error: not found" {
    <: "  PASS: string return\n"
  }
}

function test_string_param_transform() {
  <: "\nTest string parameter transformation:\n"

  function add_prefix(str) {
    return ">> " + str
  }

  result1 = add_prefix("message 1")
  result2 = add_prefix("message 2")

  <: %"  result1 = \"{result1}\"\n"
  <: %"  result2 = \"{result2}\"\n"

  <: "  PASS: string transform\n"
}

function test_string_array_param() {
  <: "\nTest array of strings as parameter:\n"

  function concat_all(strs) {
    result = ""
    for s : strs {
      result = result + s
    }
    return result
  }

  arr = ["a", "b", "c"]
  combined = concat_all(arr)
  <: %"  combined = \"{combined}\"\n"

  assert(combined == "abc")
  if combined == "abc" {
    <: "  PASS: string array param\n"
  }
}

function test_string_in_class_method() {
  <: "\nTest string in class method:\n"

  class TextProcessor {
    prefix = ""

    function set_prefix(p) {
      prefix = p
    }

    function process(text) {
      return prefix + text
    }
  }

  proc = TextProcessor()
  proc.set_prefix(">>> ")
  result = proc.process("hello")

  <: %"  \"{result}\"\n"

  <: "  PASS: string in class method\n"
}

function test_string_condition_param() {
  <: "\nTest string in conditional function:\n"

  function classify(text) {
    if text == "error" {
      return "ERR"
    } else if text == "warning" {
      return "WARN"
    } else {
      return "OK"
    }
  }

  <: %"  classify(\"error\") = \"{classify(\"error\")}\"\n"
  <: %"  classify(\"warning\") = \"{classify(\"warning\")}\"\n"
  <: %"  classify(\"normal\") = \"{classify(\"normal\")}\"\n"

  <: "  PASS: string condition param\n"
}

function test_string_with_default_param() {
  <: "\nTest string with default parameter:\n"

  function greet_name(name = "Guest") {
    return "Hello, " + name + "!"
  }

  <: %"  \"{greet_name()}\"\n"
  <: %"  \"{greet_name(\"User\")}\"\n"

  <: "  PASS: string default param\n"
}

function test_multiline_string_param() {
  <: "\nTest multiline string as parameter:\n"

  function format_block(text) {
    <: "  --- block start ---\n"
    <: text
    <: "\n  --- block end ---\n"
  }

  format_block("Line 1\nLine 2\nLine 3")

  <: "  PASS: multiline string param\n"
}

function test_string_builder() {
  <: "\nTest string builder pattern:\n"

  function build_sentence(words) {
    sentence = ""
    count = 0
    for w : words {
      if count > 0 {
        sentence = sentence + " "
      }
      sentence = sentence + w
      count = count + 1
    }
    return sentence
  }

  words = ["The", "quick", "brown", "fox"]
  result = build_sentence(words)
  <: %"  \"{result}\"\n"

  <: "  PASS: string builder\n"
}

<: "=== String Function Tests ===\n"
test_string_param()
test_string_return()
test_string_param_transform()
test_string_array_param()
test_string_in_class_method()
test_string_condition_param()
test_string_with_default_param()
test_multiline_string_param()
test_string_builder()
<: "\n=== All Tests Completed ===\n"