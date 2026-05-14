#!al
# Test output formatting

function test_basic_formatting() {
  <: "Test basic formatting:\n"

  # Simple line
  <: "hello world\n"

  # Multiple lines
  <: "line 1\n"
  <: "line 2\n"
  <: "line 3\n"

  <: "  PASS: basic formatting\n"
}

function test_tab_alignment() {
  <: "\nTest tab alignment:\n"

  <: "column1\tcolumn2\tcolumn3\n"
  <: "val1\tval2\tval3\n"
  <: "a\tb\tc\n"

  <: "  PASS: tab alignment\n"
}

function test_table_format() {
  <: "\nTest table format:\n"

  <: "Name\t\tAge\t\tScore\n"
  <: "Alice\t\t25\t\t95\n"
  <: "Bob\t\t30\t\t88\n"
  <: "Charlie\t\t22\t\t92\n"

  <: "  PASS: table format\n"
}

function test_spaced_output() {
  <: "\nTest spaced output:\n"

  <: "  indented text\n"
  <: "    more indented\n"
  <: "      deepest indent\n"

  <: "  PASS: spaced output\n"
}

function test_line_separators() {
  <: "\nTest line separators:\n"

  <: "=== Section 1 ===\n"
  <: "content...\n"
  <: "--- separator ---\n"
  <: "more content...\n"
  <: "=== End ===\n"

  <: "  PASS: line separators\n"
}

function test_fstring_format() {
  <: "\nTest f-string formatting:\n"

  x = 42
  <: f"value: {x}\n"

  y = 3.14159
  <: f"float: {y}\n"

  <: f"combined: {x}, {y}\n"

  <: "  PASS: f-string format\n"
}

function test_aligned_numbers() {
  <: "\nTest aligned numbers:\n"

  <: f"{1}\t\t{10}\t\t{100}\n"
  <: f"{2}\t\t{20}\t\t{200}\n"
  <: f"{3}\t\t{30}\t\t{300}\n"

  <: "  PASS: aligned numbers\n"
}

function test_header_footer() {
  <: "\nTest header/footer format:\n"

  <: "=================================\n"
  <: "          Report\n"
  <: "=================================\n"
  <: "Data line 1\n"
  <: "Data line 2\n"
  <: "=================================\n"

  <: "  PASS: header/footer\n"
}

function test_inline_format() {
  <: "\nTest inline format:\n"

  <: "[INFO] message 1\n"
  <: "[WARN] message 2\n"
  <: "[ERROR] message 3\n"

  <: "  PASS: inline format\n"
}

function test_multiline_block() {
  <: "\nTest multiline block:\n"

  <: "/*\n"
  <: " * Block comment style\n"
  <: " * Multiple lines\n"
  <: " */\n"

  <: "  PASS: multiline block\n"
}

<: "=== Output Formatting Tests ===\n"
test_basic_formatting()
test_tab_alignment()
test_table_format()
test_spaced_output()
test_line_separators()
test_fstring_format()
test_aligned_numbers()
test_header_footer()
test_inline_format()
test_multiline_block()
<: "\n=== All Tests Completed ===\n"