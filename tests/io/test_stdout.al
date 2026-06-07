#!al
# Test standard output operator <: (stdout)

function TestBasicOutput() {
  print("Test basic output <: :\n")  #  print() is a built-in function, as well as <: (stdout)

  # Output string
  <: "  hello world\n"

  # Output number
  <: 100
  <: "\n"

  # Output expression result
  <: 5 + 10
  <: "\n"

  <: "  PASS: basic output\n"
}

function TestOutputMultiple() {
  <: "\nTest multiple outputs:\n"

  # Multiple values on same line
  <: "  value1: "
  <: 10
  <: ", value2: "
  <: 20
  <: "\n"

  <: "  PASS: multiple outputs\n"
}

function TestOutputVariables() {
  <: "\nTest output variables:\n"

  x = 42
  y = 3.14
  msg = "test"

  <: "  x = "
  <: x
  <: "\n"

  <: "  y = "
  <: y
  <: "\n"

  <: "  msg = "
  <: msg
  <: "\n"

  <: "  PASS: output variables\n"
}

function TestOutputArray() {
  <: "\nTest output array:\n"

  arr = [1, 2, 3, 4, 5]
  <: "  array = "
  <: arr
  <: "\n"

  <: "  PASS: output array\n"
}

function TestOutputInLoop() {
  <: "\nTest output in loop:\n"

  i = 0
  while i < 5 {
    <: "  iteration "
    <: i
    <: "\n"
    i = i + 1
  }

  <: "  PASS: output in loop\n"
}

function TestOutputInFunction() {
  <: "\nTest output in function:\n"

  function PrintLine(n) {
    <: "    line "
    <: n
    <: "\n"
  }

  PrintLine(1)
  PrintLine(2)
  PrintLine(3)

  <: "  PASS: output in function\n"
}

function TestOutputConditional() {
  <: "\nTest output in conditional:\n"

  x = 10

  if x > 5 {
    <: "  x is greater than 5\n"
  } else {
    <: "  x is not greater than 5\n"
  }

  <: "  PASS: output conditional\n"
}

function TestOutputWithNewline() {
  <: "\nTest output with explicit newline:\n"

  <: "line1\nline2\nline3\n"

  <: "  PASS: output with newline\n"
}

function TestOutputEmpty() {
  <: "\nTest output empty string:\n"

  <: ""
  <: "after empty\n"

  <: "  PASS: output empty\n"
}

<: "=== Standard Output Tests ===\n"
TestBasicOutput()
TestOutputMultiple()
TestOutputVariables()
TestOutputArray()
TestOutputInLoop()
TestOutputInFunction()
TestOutputConditional()
TestOutputWithNewline()
TestOutputEmpty()
<: "\n=== All Tests Completed ===\n"