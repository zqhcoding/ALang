#!al
# Test output of various types

function test_output_int() {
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

function test_output_float() {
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

function test_output_string() {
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

function test_output_bool() {
  <: "\nTest output bool:\n"

  <: true
  <: "\n"

  <: false
  <: "\n"

  <: "  PASS: bool output\n"
}

function test_output_array() {
  <: "\nTest output array:\n"

  <: [1, 2, 3]
  <: "\n"

  <: []
  <: " (empty array)\n"

  <: ["a", "b", "c"]
  <: "\n"

  <: "  PASS: array output\n"
}

function test_output_expression() {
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

function test_output_object() {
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

function test_output_fstring() {
  <: "\nTest output f-string:\n"

  x = 100
  <: %"value = {x}\n"

  <: %"result = {5 * 10}\n"

  <: "  PASS: f-string output\n"
}

function test_output_mixed_line() {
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
test_output_int()
test_output_float()
test_output_string()
test_output_bool()
test_output_array()
test_output_expression()
test_output_object()
test_output_fstring()
test_output_mixed_line()
<: "\n=== All Tests Completed ===\n"