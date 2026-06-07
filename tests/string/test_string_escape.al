#!al
# Test string escape sequences: \n, \t, \\, \"

function TestNewlineEscape() {
  <: "Test newline escape \\n:\n"

  str = "hello\nworld"
  <: str
  <: "\n"

  <: "  PASS: newline escape\n"
}

function TestTabEscape() {
  <: "\nTest tab escape \\t:\n"

  str = "col1\tcol2\tcol3"
  <: str
  <: "\n"

  <: "  PASS: tab escape\n"
}

function TestBackslashEscape() {
  <: "\nTest backslash escape \\:\n"

  # Escaped backslash
  str = "path\\to\\file"
  <: %"  \"{str}\"\n"

  <: "  PASS: backslash escape\n"
}

function TestQuoteEscape() {
  <: "\nTest quote escape \\\":\n"

  # Escaped quotes inside string
  str = "she said \"hello\""
  <: %"  \"{str}\"\n"

  <: "  PASS: quote escape\n"
}

function TestMixedEscapes() {
  <: "\nTest mixed escape sequences:\n"

  str = "line1\nline2\t\"quoted\"\nline3\\path"
  <: "  mixed escapes:\n"
  <: str
  <: "\n"

  <: "  PASS: mixed escapes\n"
}

function TestEscapeAtStartEnd() {
  <: "\nTest escape at boundaries:\n"

  start = "\nleading newline"
  <: start
  <: "\n"

  end = "trailing newline\n"
  <: end
  <: "---\n"

  <: "  PASS: escape at boundaries\n"
}

function TestDoubleEscape() {
  <: "\nTest double escape sequences:\n"

  str = "two\\n\\nnewlines"
  <: %"  {str}\n"

  <: "  PASS: double escape\n"
}

function TestEscapeInConcat() {
  <: "\nTest escape in concatenation:\n"

  line1 = "first\n"
  line2 = "second\t"
  line3 = "third"

  result = line1 + line2 + line3
  <: "  concat with escapes:\n"
  <: result
  <: "\n"

  <: "  PASS: escape in concat\n"
}

function TestEscapeComparison() {
  <: "\nTest escape string comparison:\n"

  str1 = "hello\nworld"
  str2 = "hello\nworld"

  assert(str1 == str2)
  if str1 == str2 {
    <: "  PASS: escape strings compare equal\n"
  } else {
    <: "  FAIL: escape strings differ\n"
  }
}

function TestEscapeInFstring() {
  <: "\nTest escape in f-string:\n"

  name = "test"
  result = %"value={name}\nnext line"
  <: "  f-string with escape:\n"
  <: result
  <: "\n"

  <: "  PASS: escape in f-string\n"
}

<: "=== String Escape Tests ===\n"
TestNewlineEscape()
TestTabEscape()
TestBackslashEscape()
TestQuoteEscape()
TestMixedEscapes()
TestEscapeAtStartEnd()
TestDoubleEscape()
TestEscapeInConcat()
TestEscapeComparison()
TestEscapeInFstring()
<: "\n=== All Tests Completed ===\n"