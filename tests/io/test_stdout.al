#!al
# Test standard output operator <: (stdout)

function test_basic_output() {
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

function test_output_multiple() {
  <: "\nTest multiple outputs:\n"

  # Multiple values on same line
  <: "  value1: "
  <: 10
  <: ", value2: "
  <: 20
  <: "\n"

  <: "  PASS: multiple outputs\n"
}

function test_output_variables() {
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

function test_output_array() {
  <: "\nTest output array:\n"

  arr = [1, 2, 3, 4, 5]
  <: "  array = "
  <: arr
  <: "\n"

  <: "  PASS: output array\n"
}

function test_output_in_loop() {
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

function test_output_in_function() {
  <: "\nTest output in function:\n"

  function print_line(n) {
    <: "    line "
    <: n
    <: "\n"
  }

  print_line(1)
  print_line(2)
  print_line(3)

  <: "  PASS: output in function\n"
}

function test_output_conditional() {
  <: "\nTest output in conditional:\n"

  x = 10

  if x > 5 {
    <: "  x is greater than 5\n"
  } else {
    <: "  x is not greater than 5\n"
  }

  <: "  PASS: output conditional\n"
}

function test_output_with_newline() {
  <: "\nTest output with explicit newline:\n"

  <: "line1\nline2\nline3\n"

  <: "  PASS: output with newline\n"
}

function test_output_empty() {
  <: "\nTest output empty string:\n"

  <: ""
  <: "after empty\n"

  <: "  PASS: output empty\n"
}

<: "=== Standard Output Tests ===\n"
test_basic_output()
test_output_multiple()
test_output_variables()
test_output_array()
test_output_in_loop()
test_output_in_function()
test_output_conditional()
test_output_with_newline()
test_output_empty()
<: "\n=== All Tests Completed ===\n"