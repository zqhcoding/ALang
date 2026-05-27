#!al
# Test C-style comments (//) handling
// This is a C-style comment
// Multiple C-style comments
// should be ignored

class TestComments {
  // Comment inside class
  x = 5
  // Another comment
}

function test_c_style_comments() {
  <: "Test C-style comments:\n"
  // Comment in function
  t = TestComments()
  <: %"  x = {t.x}\n"
  // End comment
  <: "  PASS: C-style comments\n"
}

test_c_style_comments()