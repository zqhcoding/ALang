#!al
# Test comment syntax
# This is a # style comment

function test_hash_comments() {
  <: "Test # style comments:\n"

  # Single line # comment
  x = 10  # inline comment after code
  <: f"  x = {x}\n"

  # Multiple # comments
  # Comment 1
  # Comment 2
  # Comment 3
  y = 20
  <: f"  y = {y}\n"

  # Comment at end of line
  z = x + y  # Sum of x and y
  <: f"  z = {z}\n"

  assert(z == 30)
  if z == 30 {
    <: "  PASS: # comments work\n"
  }
}

function test_double_slash_comments() {
  <: "\nTest // style comments:\n"

  // Single line // comment
  a = 5  // inline comment after code
  <: f"  a = {a}\n"

  // Multiple // comments
  // Comment line 1
  // Comment line 2
  b = 10
  <: f"  b = {b}\n"

  // Comment at end
  c = a * b  // Product
  <: f"  c = {c}\n"

  assert(c == 50)
  if c == 50 {
    <: "  PASS: // comments work\n"
  }
}

function test_mixed_comments() {
  <: "\nTest mixed comment styles:\n"

  # Hash comment
  val1 = 1  # hash style

  // Double slash comment
  val2 = 2  // double slash style

  # Another hash
  // Another double slash
  val3 = val1 + val2  # Mixed inline

  <: f"  val3 = {val3}\n"

  assert(val3 == 3)
  if val3 == 3 {
    <: "  PASS: mixed comments work\n"
  }
}

function test_comments_in_blocks() {
  <: "\nTest comments inside code blocks:\n"

  # Comment before block
  if true {
    # Comment inside if block
    inner = 100  # inline inside block
    <: f"    inner = {inner}\n"
  }
  # Comment after block

  <: "  PASS: comments in blocks work\n"
}

<: "=== Comment Tests ===\n"
test_hash_comments()
test_double_slash_comments()
test_mixed_comments()
test_comments_in_blocks()
<: "\n=== All Tests Completed ===\n"