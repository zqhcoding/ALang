#!al
# Test multi-line strings with embedded newlines

function test_embedded_newline() {
  <: "Test embedded newline in string:\n"

  # String with explicit newline
  multi = "line1\nline2"
  <: "  multi-line string:\n"
  <: multi
  <: "\n"

  <: "  PASS: embedded newline\n"
}

function test_multiple_newlines() {
  <: "\nTest multiple newlines:\n"

  multi = "a\nb\n\nc"
  <: "  multiple newlines:\n"
  <: multi
  <: "\n"

  <: "  PASS: multiple newlines\n"
}

function test_newline_at_end() {
  <: "\nTest newline at end:\n"

  end_nl = "text\n"
  <: "  with trailing newline:\n"
  <: end_nl
  <: "---\n"

  <: "  PASS: newline at end\n"
}

function test_newline_at_start() {
  <: "\nTest newline at start:\n"

  start_nl = "\ntext"
  <: "  with leading newline:\n"
  <: start_nl
  <: "\n"

  <: "  PASS: newline at start\n"
}

function test_literal_multiline() {
  <: "\nTest literal multiline string:\n"

  # Literal multi-line string in source
  literal = "this is
a literal
multiline string"
  <: "  literal multiline:\n"
  <: literal
  <: "\n"

  <: "  PASS: literal multiline\n"
}

function test_multiline_concat() {
  <: "\nTest multiline concatenation:\n"

  line1 = "first line\n"
  line2 = "second line\n"
  line3 = "third line"

  result = line1 + line2 + line3
  <: "  concatenated multiline:\n"
  <: result
  <: "\n"

  <: "  PASS: multiline concat\n"
}

function test_multiline_in_array() {
  <: "\nTest multiline string in array:\n"

  arr = ["line one\nline two", "single line"]
  <: "  multiline in array:\n"
  <: arr[0]
  <: "\n"
  <: arr[1]
  <: "\n"

  <: "  PASS: multiline in array\n"
}

function test_multiline_as_param() {
  <: "\nTest multiline as parameter:\n"

  function print_multi(s) {
    <: "  received:\n"
    <: s
    <: "\n"
  }

  print_multi("param line1\nparam line2")

  <: "  PASS: multiline as param\n"
}

<: "=== Multiline String Tests ===\n"
test_embedded_newline()
test_multiple_newlines()
test_newline_at_end()
test_newline_at_start()
test_literal_multiline()
test_multiline_concat()
test_multiline_in_array()
test_multiline_as_param()
<: "\n=== All Tests Completed ===\n"