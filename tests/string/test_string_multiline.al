#!al
# Test multi-line strings with embedded newlines

function TestEmbeddedNewline() {
  <: "Test embedded newline in string:\n"

  # String with explicit newline
  multi = "line1\nline2"
  <: "  multi-line string:\n"
  <: multi
  <: "\n"

  <: "  PASS: embedded newline\n"
}

function TestMultipleNewlines() {
  <: "\nTest multiple newlines:\n"

  multi = "a\nb\n\nc"
  <: "  multiple newlines:\n"
  <: multi
  <: "\n"

  <: "  PASS: multiple newlines\n"
}

function TestNewlineAtEnd() {
  <: "\nTest newline at end:\n"

  endNl = "text\n"
  <: "  with trailing newline:\n"
  <: endNl
  <: "---\n"

  <: "  PASS: newline at end\n"
}

function TestNewlineAtStart() {
  <: "\nTest newline at start:\n"

  startNl = "\ntext"
  <: "  with leading newline:\n"
  <: startNl
  <: "\n"

  <: "  PASS: newline at start\n"
}

function TestLiteralMultiline() {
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

function TestMultilineConcat() {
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

function TestMultilineInArray() {
  <: "\nTest multiline string in array:\n"

  arr = ["line one\nline two", "single line"]
  <: "  multiline in array:\n"
  <: arr[0]
  <: "\n"
  <: arr[1]
  <: "\n"

  <: "  PASS: multiline in array\n"
}

function TestMultilineAsParam() {
  <: "\nTest multiline as parameter:\n"

  function PrintMulti(s) {
    <: "  received:\n"
    <: s
    <: "\n"
  }

  PrintMulti("param line1\nparam line2")

  <: "  PASS: multiline as param\n"
}

<: "=== Multiline String Tests ===\n"
TestEmbeddedNewline()
TestMultipleNewlines()
TestNewlineAtEnd()
TestNewlineAtStart()
TestLiteralMultiline()
TestMultilineConcat()
TestMultilineInArray()
TestMultilineAsParam()
<: "\n=== All Tests Completed ===\n"