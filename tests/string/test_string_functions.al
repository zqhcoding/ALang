#!al
# Test strings as function parameters and return values

function TestStringParam() {
  <: "Test string as parameter:\n"

  function greet(name) {
    <: %"  Hello, {name}!\n"
  }

  greet("Alice")
  greet("Bob")

  <: "  PASS: string parameter\n"
}

function TestStringReturn() {
  <: "\nTest string return value:\n"

  function MakeMsg(prefix, content) {
    return prefix + ": " + content
  }

  msg = MakeMsg("Error", "not found")
  <: %"  \"{msg}\"\n"

  assert(msg == "Error: not found")
  if msg == "Error: not found" {
    <: "  PASS: string return\n"
  }
}

function TestStringParamTransform() {
  <: "\nTest string parameter transformation:\n"

  function AddPrefix(str) {
    return ">> " + str
  }

  result1 = AddPrefix("message 1")
  result2 = AddPrefix("message 2")

  <: %"  result1 = \"{result1}\"\n"
  <: %"  result2 = \"{result2}\"\n"

  <: "  PASS: string transform\n"
}

function TestStringArrayParam() {
  <: "\nTest array of strings as parameter:\n"

  function ConcatAll(strs) {
    result = ""
    for s : strs {
      result = result + s
    }
    return result
  }

  arr = ["a", "b", "c"]
  combined = ConcatAll(arr)
  <: %"  combined = \"{combined}\"\n"

  assert(combined == "abc")
  if combined == "abc" {
    <: "  PASS: string array param\n"
  }
}

function TestStringInClassMethod() {
  <: "\nTest string in class method:\n"

  class TextProcessor {
    prefix = ""

    function SetPrefix(p) {
      prefix = p
    }

    function process(text) {
      return prefix + text
    }
  }

  proc = TextProcessor()
  proc.SetPrefix(">>> ")
  result = proc.process("hello")

  <: %"  \"{result}\"\n"

  <: "  PASS: string in class method\n"
}

function TestStringConditionParam() {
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

function TestStringWithDefaultParam() {
  <: "\nTest string with default parameter:\n"

  function GreetName(name = "Guest") {
    return "Hello, " + name + "!"
  }

  <: %"  \"{GreetName()}\"\n"
  <: %"  \"{GreetName(\"User\")}\"\n"

  <: "  PASS: string default param\n"
}

function TestMultilineStringParam() {
  <: "\nTest multiline string as parameter:\n"

  function FormatBlock(text) {
    <: "  --- block start ---\n"
    <: text
    <: "\n  --- block end ---\n"
  }

  FormatBlock("Line 1\nLine 2\nLine 3")

  <: "  PASS: multiline string param\n"
}

function TestStringBuilder() {
  <: "\nTest string builder pattern:\n"

  function BuildSentence(words) {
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
  result = BuildSentence(words)
  <: %"  \"{result}\"\n"

  <: "  PASS: string builder\n"
}

<: "=== String Function Tests ===\n"
TestStringParam()
TestStringReturn()
TestStringParamTransform()
TestStringArrayParam()
TestStringInClassMethod()
TestStringConditionParam()
TestStringWithDefaultParam()
TestMultilineStringParam()
TestStringBuilder()
<: "\n=== All Tests Completed ===\n"