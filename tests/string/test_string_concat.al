#!al
# Test string concatenation with + operator

function test_basic_concat() {
  <: "Test basic string concatenation:\n"

  str1 = "hello"
  str2 = "world"

  result = str1 + str2
  <: %"  \"hello\" + \"world\" = \"{result}\"\n"

  assert(result == "helloworld")
  if result == "helloworld" {
    <: "  PASS: basic concat\n"
  }
}

function test_concat_with_space() {
  <: "\nTest concatenation with space:\n"

  a = "hello"
  b = " "
  c = "world"

  result = a + b + c
  <: %"  \"hello\" + \" \" + \"world\" = \"{result}\"\n"

  assert(result == "hello world")
  if result == "hello world" {
    <: "  PASS: concat with space\n"
  }
}

function test_multi_string_concat() {
  <: "\nTest multiple string concatenation:\n"

  result = "a" + "b" + "c" + "d" + "e"
  <: %"  \"a\"+\"b\"+\"c\"+\"d\"+\"e\" = \"{result}\"\n"

  assert(result == "abcde")
  if result == "abcde" {
    <: "  PASS: multi string concat\n"
  }
}

function test_concat_with_variable() {
  <: "\nTest concatenation with variable:\n"

  prefix = "prefix_"
  suffix = "_suffix"

  full = prefix + "middle" + suffix
  <: %"  full = \"{full}\"\n"

  assert(full == "prefix_middle_suffix")
  if full == "prefix_middle_suffix" {
    <: "  PASS: concat with variable\n"
  }
}

function test_concat_empty() {
  <: "\nTest concatenation with empty string:\n"

  empty = ""
  non_empty = "text"

  result1 = empty + non_empty
  <: %"  \"\" + \"text\" = \"{result1}\"\n"

  result2 = non_empty + empty
  <: %"  \"text\" + \"\" = \"{result2}\"\n"

  assert(result1 == "text" && result2 == "text")
  if result1 == "text" && result2 == "text" {
    <: "  PASS: concat with empty\n"
  }
}

function test_concat_in_loop() {
  <: "\nTest concatenation in loop:\n"

  result = ""
  arr = ["a", "b", "c"]

  for x : arr {
    result = result + x
  }
  <: %"  loop concat result = \"{result}\"\n"

  assert(result == "abc")
  if result == "abc" {
    <: "  PASS: concat in loop\n"
  }
}

function test_concat_number_to_string() {
  <: "\nTest number concatenation (implicit conversion):\n"

  num = 10
  str = "value: "

  result = str + num
  <: %"  \"value: \" + 10 = \"{result}\"\n"

  <: "  PASS: number to string concat\n"
}

function test_concat_from_function() {
  <: "\nTest concatenation from function:\n"

  function make_sentence(who, action, what) {
    return who + " " + action + " " + what
  }

  sentence = make_sentence("cat", "eats", "fish")
  <: %"  sentence = \"{sentence}\"\n"

  assert(sentence == "cat eats fish")
  if sentence == "cat eats fish" {
    <: "  PASS: concat from function\n"
  }
}

function test_concat_chain_expression() {
  <: "\nTest concatenation in expression:\n"

  x = "x"
  y = "y"
  z = "z"

  result = x + y + z + x + y + z
  <: %"  chained = \"{result}\"\n"

  assert(result == "xyzxyz")
  if result == "xyzxyz" {
    <: "  PASS: concat chain expression\n"
  }
}

<: "=== String Concatenation Tests ===\n"
test_basic_concat()
test_concat_with_space()
test_multi_string_concat()
test_concat_with_variable()
test_concat_empty()
test_concat_in_loop()
test_concat_number_to_string()
test_concat_from_function()
test_concat_chain_expression()
<: "\n=== All Tests Completed ===\n"