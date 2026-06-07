#!al
# Test output of various types

function TestOutputInt() {
  <: "Test output int:\n"

  <: 0
  <: "\n"

  <: 42
  <: "\n"

  <: -10
  <: "\n"

  <: 999999
  <: "\n"

  <: "  PASS: int output\n"
}

function TestOutputFloat() {
  <: "\nTest output float:\n"

  <: 3.14
  <: "\n"

  <: 0.001
  <: "\n"

  <: -2.718
  <: "\n"

  <: 123.456
  <: "\n"

  <: "  PASS: float output\n"
}

function TestOutputString() {
  <: "\nTest output string:\n"

  <: "hello"
  <: "\n"

  <: ""
  <: " (empty)\n"

  <: "hello world"
  <: "\n"

  <: "with\nnewline"
  <: "\n"

  <: "  PASS: string output\n"
}

function TestOutputBool() {
  <: "\nTest output bool:\n"

  <: true
  <: "\n"

  <: false
  <: "\n"

  <: "  PASS: bool output\n"
}

function TestOutputArray() {
  <: "\nTest output array:\n"

  <: [1, 2, 3]
  <: "\n"

  <: []
  <: " (empty array)\n"

  <: ["a", "b", "c"]
  <: "\n"

  <: "  PASS: array output\n"
}

function TestOutputExpression() {
  <: "\nTest output expression:\n"

  <: 5 + 10
  <: "\n"

  <: 100 / 5
  <: "\n"

  <: 3.14 * 2
  <: "\n"

  <: "hello" + " world"
  <: "\n"

  <: 10 > 5
  <: "\n"

  <: "  PASS: expression output\n"
}

function TestOutputObject() {
  <: "\nTest output object:\n"

  class Point {
    x = 10
    y = 20
  }

  p = Point()
  <: p
  <: "\n"

  <: "  PASS: object output\n"
}

function TestOutputFstring() {
  <: "\nTest output f-string:\n"

  x = 100
  <: %"value = {x}\n"

  <: %"result = {5 * 10}\n"

  <: "  PASS: f-string output\n"
}

function TestOutputMixedLine() {
  <: "\nTest mixed types on line:\n"

  <: "int: "
  <: 10
  <: ", float: "
  <: 3.14
  <: ", str: "
  <: "text"
  <: "\n"

  <: "  PASS: mixed output\n"
}

<: "=== Output Type Tests ===\n"
TestOutputInt()
TestOutputFloat()
TestOutputString()
TestOutputBool()
TestOutputArray()
TestOutputExpression()
TestOutputObject()
TestOutputFstring()
TestOutputMixedLine()
<: "\n=== All Tests Completed ===\n"