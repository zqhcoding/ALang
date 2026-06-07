#!al
# Test output formatting

function TestBasicFormatting() {
  <: "Test basic formatting:\n"

  # Simple line
  <: "hello world\n"

  # Multiple lines
  <: "line 1\n"
  <: "line 2\n"
  <: "line 3\n"

  <: "  PASS: basic formatting\n"
}

function TestTabAlignment() {
  <: "\nTest tab alignment:\n"

  <: "column1\tcolumn2\tcolumn3\n"
  <: "val1\tval2\tval3\n"
  <: "a\tb\tc\n"

  <: "  PASS: tab alignment\n"
}

function TestTableFormat() {
  <: "\nTest table format:\n"

  <: "Name\t\tAge\t\tScore\n"
  <: "Alice\t\t25\t\t95\n"
  <: "Bob\t\t30\t\t88\n"
  <: "Charlie\t\t22\t\t92\n"

  <: "  PASS: table format\n"
}

function TestSpacedOutput() {
  <: "\nTest spaced output:\n"

  <: "  indented text\n"
  <: "    more indented\n"
  <: "      deepest indent\n"

  <: "  PASS: spaced output\n"
}

function TestLineSeparators() {
  <: "\nTest line separators:\n"

  <: "=== Section 1 ===\n"
  <: "content...\n"
  <: "--- separator ---\n"
  <: "more content...\n"
  <: "=== End ===\n"

  <: "  PASS: line separators\n"
}

function TestFstringFormat() {
  <: "\nTest f-string formatting:\n"

  x = 42
  <: %"value: {x}\n"

  y = 3.14159
  <: %"float: {y}\n"

  <: %"combined: {x}, {y}\n"

  <: "  PASS: f-string format\n"
}

function TestAlignedNumbers() {
  <: "\nTest aligned numbers:\n"

  <: %"{1}\t\t{10}\t\t{100}\n"
  <: %"{2}\t\t{20}\t\t{200}\n"
  <: %"{3}\t\t{30}\t\t{300}\n"

  <: "  PASS: aligned numbers\n"
}

function TestHeaderFooter() {
  <: "\nTest header/footer format:\n"

  <: "=================================\n"
  <: "          Report\n"
  <: "=================================\n"
  <: "Data line 1\n"
  <: "Data line 2\n"
  <: "=================================\n"

  <: "  PASS: header/footer\n"
}

function TestInlineFormat() {
  <: "\nTest inline format:\n"

  <: "[INFO] message 1\n"
  <: "[WARN] message 2\n"
  <: "[ERROR] message 3\n"

  <: "  PASS: inline format\n"
}

function TestMultilineBlock() {
  <: "\nTest multiline block:\n"

  <: "/*\n"
  <: " * Block comment style\n"
  <: " * Multiple lines\n"
  <: " */\n"

  <: "  PASS: multiline block\n"
}

<: "=== Output Formatting Tests ===\n"
TestBasicFormatting()
TestTabAlignment()
TestTableFormat()
TestSpacedOutput()
TestLineSeparators()
TestFstringFormat()
TestAlignedNumbers()
TestHeaderFooter()
TestInlineFormat()
TestMultilineBlock()
<: "\n=== All Tests Completed ===\n"