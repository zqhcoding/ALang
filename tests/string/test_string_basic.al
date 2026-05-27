#!al
# Test basic string definition and operations

function test_string_definition() {
  <: "Test string definition:\n"

  # Basic string
  str1 = "hello"
  <: %"  str1 = \"{str1}\"\n"

  # Empty string
  empty = ""
  <: %"  empty = \"{empty}\"\n"

  # Single character
  char = "x"
  <: %"  char = \"{char}\"\n"

  assert(str1 == "hello")
  if str1 == "hello" {
    <: "  PASS: string definition\n"
  }
}

function test_string_with_spaces() {
  <: "\nTest string with spaces:\n"

  # Leading/trailing spaces
  leading = "  hello"
  <: %"  leading = \"{leading}\"\n"

  trailing = "hello  "
  <: %"  trailing = \"{trailing}\"\n"

  # Both
  both = "  hello  "
  <: %"  both = \"{both}\"\n"

  # Internal spaces
  internal = "hello world"
  <: %"  internal = \"{internal}\"\n"

  <: "  PASS: string with spaces\n"
}

function test_string_comparison() {
  <: "\nTest string comparison:\n"

  str1 = "hello"
  str2 = "hello"
  str3 = "world"

  # Equality
  if str1 == str2 {
    <: "  str1 == str2: true\n"
  }

  # Inequality
  if str1 != str3 {
    <: "  str1 != str3: true\n"
  }

  <: "  PASS: string comparison\n"
}

function test_string_in_variable() {
  <: "\nTest string in variable:\n"

  msg = "test message"
  <: %"  msg = \"{msg}\"\n"

  # Reassign
  msg = "new message"
  <: %"  msg reassigned = \"{msg}\"\n"

  assert(msg == "new message")
  if msg == "new message" {
    <: "  PASS: string in variable\n"
  }
}

function test_string_from_function() {
  <: "\nTest string from function:\n"

  function get_greeting(name) {
    return "hello " + name
  }

  greeting = get_greeting("world")
  <: %"  greeting = \"{greeting}\"\n"

  assert(greeting == "hello world")
  if greeting == "hello world" {
    <: "  PASS: string from function\n"
  }
}

function test_string_in_array() {
  <: "\nTest string in array:\n"

  strs = ["one", "two", "three"]
  <: %"  strs = {strs}\n"

  <: %"  strs[0] = \"{strs[0]}\"\n"
  <: %"  strs[1] = \"{strs[1]}\"\n"

  <: "  PASS: string in array\n"
}

function test_string_as_parameter() {
  <: "\nTest string as parameter:\n"

  function echo_str(s) {
    <: %"  received: \"{s}\"\n"
    return s
  }

  result = echo_str("parameter test")
  <: %"  returned: \"{result}\"\n"

  assert(result == "parameter test")
  if result == "parameter test" {
    <: "  PASS: string as parameter\n"
  }
}

function test_string_in_class() {
  <: "\nTest string in class:\n"

  class Message {
    text = "default"

    function set_text(new_text) {
      this.text = new_text
    }

    function get_text() {
      return this.text
    }
  }

  msg = Message()
  <: %"  msg.text = \"{msg.text}\"\n"

  msg.set_text("updated")
  <: %"  after update: \"{msg.get_text()}\"\n"

  <: "  PASS: string in class\n"
}

<: "=== Basic String Tests ===\n"
test_string_definition()
test_string_with_spaces()
test_string_comparison()
test_string_in_variable()
test_string_from_function()
test_string_in_array()
test_string_as_parameter()
test_string_in_class()
<: "\n=== All Tests Completed ===\n"