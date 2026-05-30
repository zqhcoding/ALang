#!al
# Test block comment syntax: /* */, ''', """

function test_block_single_line() {
  <: "Test /* */ single-line:\n"
  /* single line */
  x = 10
  <: %"  x = {x}\n"
  assert(x == 10)
  <: "  PASS\n"
}

function test_block_inline() {
  <: "\nTest /* */ inline with code:\n"
  x = 5 /* inline comment */ + 3
  <: %"  x = {x}\n"
  assert(x == 8)
  <: "  PASS\n"
}

function test_block_multi_line() {
  <: "\nTest /* */ multi-line:\n"
  /*
    multi
    line
    block
  */
  x = 5
  y = 10
  <: %"  x = {x}, y = {y}\n"
  assert(x == 5 && y == 10)
  <: "  PASS\n"
}

function test_triple_single_quote() {
  <: "\nTest ''' single-line:\n"
  '''triple single quote block'''
  x = 20
  <: %"  x = {x}\n"
  assert(x == 20)
  <: "  PASS\n"
}

function test_triple_single_quote_multi() {
  <: "\nTest ''' multi-line:\n"
  '''
  multi line
  triple single quote
  '''
  x = 7
  <: %"  x = {x}\n"
  assert(x == 7)
  <: "  PASS\n"
}

function test_triple_single_quote_inline() {
  <: "\nTest ''' inline with code:\n"
  x = 3 '''comment''' + 4
  <: %"  x = {x}\n"
  assert(x == 7)
  <: "  PASS\n"
}

function test_triple_double_quote() {
  <: "\nTest \"\"\" single-line:\n"
  """triple double quote block"""
  x = 30
  <: %"  x = {x}\n"
  assert(x == 30)
  <: "  PASS\n"
}

function test_triple_double_quote_multi() {
  <: "\nTest \"\"\" multi-line:\n"
  """
  multi line
  triple double quote
  """
  x = 8
  <: %"  x = {x}\n"
  assert(x == 8)
  <: "  PASS\n"
}

function test_triple_double_quote_inline() {
  <: "\nTest \"\"\" inline with code:\n"
  x = 9 """comment""" + 1
  <: %"  x = {x}\n"
  assert(x == 10)
  <: "  PASS\n"
}

function test_mixed_styles() {
  <: "\nTest mixed comment styles:\n"
  # hash before
  val1 = 1 /* block */ val2 = 2 '''triple'''
  // double slash
  val3 = val1 + val2
  <: %"  val1 = {val1}, val2 = {val2}, val3 = {val3}\n"
  assert(val1 == 1)
  assert(val2 == 2)
  assert(val3 == 3)
  <: "  PASS\n"
}

function test_single_line_inline() {
  <: "\nTest // and # between expression operands:\n"
  a = 5 // comment
    + 3
  <: %"  a = {a}\n"
  assert(a == 8)

  b = 10 # comment
    + 7
  <: %"  b = {b}\n"
  assert(b == 17)

  c = 20 // comment1
    + 30 // comment2
    + 40
  <: %"  c = {c}\n"
  assert(c == 90)

  d = 1
    + 2 # mid expr
    + 3
  <: %"  d = {d}\n"
  assert(d == 6)
  <: "  PASS\n"
}

<: "\n=== Block and Triple-Quote Comment Tests ===\n"
test_block_single_line()
test_block_inline()
test_block_multi_line()
test_triple_single_quote()
test_triple_single_quote_multi()
test_triple_single_quote_inline()
test_triple_double_quote()
test_triple_double_quote_multi()
test_triple_double_quote_inline()
test_mixed_styles()
test_single_line_inline()
<: "\n=== All Tests Completed ===\n"
