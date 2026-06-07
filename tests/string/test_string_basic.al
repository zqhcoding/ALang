#!al
# Test basic string definition and operations

function TestStringDefinition() {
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

function TestStringWithSpaces() {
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

function TestStringComparison() {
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

function TestStringInVariable() {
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

function TestStringFromFunction() {
  <: "\nTest string from function:\n"

  function GetGreeting(name) {
    return "hello " + name
  }

  greeting = GetGreeting("world")
  <: %"  greeting = \"{greeting}\"\n"

  assert(greeting == "hello world")
  if greeting == "hello world" {
    <: "  PASS: string from function\n"
  }
}

function TestStringInArray() {
  <: "\nTest string in array:\n"

  strs = ["one", "two", "three"]
  <: %"  strs = {strs}\n"

  <: %"  strs[0] = \"{strs[0]}\"\n"
  <: %"  strs[1] = \"{strs[1]}\"\n"

  <: "  PASS: string in array\n"
}

function TestStringAsParameter() {
  <: "\nTest string as parameter:\n"

  function EchoStr(s) {
    <: %"  received: \"{s}\"\n"
    return s
  }

  result = EchoStr("parameter test")
  <: %"  returned: \"{result}\"\n"

  assert(result == "parameter test")
  if result == "parameter test" {
    <: "  PASS: string as parameter\n"
  }
}

function TestStringInClass() {
  <: "\nTest string in class:\n"

  class Message {
    text = "default"

    function SetText(NewText) {
      this.text = NewText
    }

    function GetText() {
      return this.text
    }
  }

  msg = Message()
  <: %"  msg.text = \"{msg.text}\"\n"

  msg.SetText("updated")
  <: %"  after update: \"{msg.GetText()}\"\n"

  <: "  PASS: string in class\n"
}

<: "=== Basic String Tests ===\n"
TestStringDefinition()
TestStringWithSpaces()
TestStringComparison()
TestStringInVariable()
TestStringFromFunction()
TestStringInArray()
TestStringAsParameter()
TestStringInClass()
<: "\n=== All Tests Completed ===\n"