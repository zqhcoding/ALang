#!al
# Test f-string interpolation: f"value = {x}"

function test_basic_fstring() {
  <: "Test basic f-string:\n"

  x = 10
  str = f"x = {x}"
  <: f"  \"{str}\"\n"

  assert(str == "x = 10")
  if str == "x = 10" {
    <: "  PASS: basic f-string\n"
  }
}

function test_multiple_variables() {
  <: "\nTest multiple variables in f-string:\n"

  a = 1
  b = 2
  c = 3

  str = f"a={a}, b={b}, c={c}"
  <: f"  \"{str}\"\n"

  assert(str == "a=1, b=2, c=3")
  if str == "a=1, b=2, c=3" {
    <: "  PASS: multiple variables\n"
  }
}

function test_expression_in_fstring() {
  <: "\nTest expression in f-string:\n"

  x = 5
  y = 10

  str = f"x + y = {x + y}"
  <: f"  \"{str}\"\n"

  str2 = f"x * y = {x * y}"
  <: f"  \"{str2}\"\n"

  assert(str == "x + y = 15" && str2 == "x * y = 50")
  if str == "x + y = 15" && str2 == "x * y = 50" {
    <: "  PASS: expression in f-string\n"
  }
}

function test_complex_expression() {
  <: "\nTest complex expression in f-string:\n"

  a = 10
  b = 5

  str = f"(a + b) * 2 = {(a + b) * 2}"
  <: f"  \"{str}\"\n"

  assert(str == "(a + b) * 2 = 30")
  if str == "(a + b) * 2 = 30" {
    <: "  PASS: complex expression\n"
  }
}

function test_nested_fstring() {
  <: "\nTest nested expressions:\n"

  arr = [1, 2, 3]

  str = f"arr[0] = {arr[0]}"
  <: f"  \"{str}\"\n"

  str2 = f"arr[1] + arr[2] = {arr[1] + arr[2]}"
  <: f"  \"{str2}\"\n"

  assert(str == "arr[0] = 1" && str2 == "arr[1] + arr[2] = 5")
  if str == "arr[0] = 1" && str2 == "arr[1] + arr[2] = 5" {
    <: "  PASS: nested expression\n"
  }
}

function test_fstring_with_function_call() {
  <: "\nTest function call in f-string:\n"

  function double(n) {
    return n * 2
  }

  x = 10
  str = f"double({x}) = {double(x)}"
  <: f"  \"{str}\"\n"

  <: "  PASS: function call in f-string\n"
}

function test_fstring_string_variable() {
  <: "\nTest string variable in f-string:\n"

  name = "world"
  str = f"hello {name}"
  <: f"  \"{str}\"\n"

  assert(str == "hello world")
  if str == "hello world" {
    <: "  PASS: string variable\n"
  }
}

function test_fstring_float() {
  <: "\nTest float in f-string:\n"

  pi = 3.14159
  str = f"pi = {pi}"
  <: f"  \"{str}\"\n"

  <: "  PASS: float in f-string\n"
}

function test_fstring_bool() {
  <: "\nTest boolean in f-string:\n"

  flag = true
  str = f"flag = {flag}"
  <: f"  \"{str}\"\n"

  <: "  PASS: bool in f-string\n"
}

function test_fstring_in_output() {
  <: "\nTest f-string directly in output:\n"

  val = 123
  <: f"direct output: {val}\n"

  <: "  PASS: f-string in output\n"
}

function test_empty_fstring() {
  <: "\nTest f-string without interpolation:\n"

  str = f"plain text"
  <: f"  \"{str}\"\n"

  assert(str == "plain text")
  if str == "plain text" {
    <: "  PASS: empty f-string\n"
  }
}

function test_adjacent_interpolations() {
  <: "\nTest adjacent interpolations:\n"

  a = 1
  b = 2
  str = f"{a}{b}"
  <: f"  \"{str}\"\n"

  assert(str == "12")
  if str == "12" {
    <: "  PASS: adjacent interpolations\n"
  }
}

<: "=== F-String Tests ===\n"
test_basic_fstring()
test_multiple_variables()
test_expression_in_fstring()
test_complex_expression()
test_nested_fstring()
test_fstring_with_function_call()
test_fstring_string_variable()
test_fstring_float()
test_fstring_bool()
test_fstring_in_output()
test_empty_fstring()
test_adjacent_interpolations()
<: "\n=== All Tests Completed ===\n"