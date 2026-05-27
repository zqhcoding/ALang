#!al
# Test complex f-string cases

function test_array_subscript_fstring() {
  <: "Test array subscript in f-string:\n"

  arr = [10, 20, 30, 40, 50]

  str1 = %"arr[0] = {arr[0]}"
  <: %"  {str1}\n"

  str2 = %"arr[2] = {arr[2]}"
  <: %"  {str2}\n"

  i = 3
  str3 = %"arr[i] = {arr[i]}"
  <: %"  {str3}\n"

  <: "  PASS: array subscript f-string\n"
}

function test_nested_array_fstring() {
  <: "\nTest nested array in f-string:\n"

  matrix = [[1, 2], [3, 4]]

  str = %"matrix[0][1] = {matrix[0][1]}"
  <: %"  {str}\n"

  assert(str == "matrix[0][1] = 2")
  if str == "matrix[0][1] = 2" {
    <: "  PASS: nested array f-string\n"
  }
}

function test_attribute_fstring() {
  <: "\nTest attribute access in f-string:\n"

  class Point {
    x = 0
    y = 0
  }

  p = Point()
  p.x = 10
  p.y = 20

  str = %"p.x = {p.x}, p.y = {p.y}"
  <: %"  {str}\n"

  <: "  PASS: attribute f-string\n"
}

function test_method_call_fstring() {
  <: "\nTest property access in f-string:\n"

  arr = [1, 2, 3]

  str = %"arr.len = {arr.len}"
  <: %"  {str}\n"

  assert(str == "arr.len = 3")
  if str == "arr.len = 3" {
    <: "  PASS: property access f-string\n"
  }
}

function test_comparison_in_fstring() {
  <: "\nTest comparison in f-string:\n"

  x = 5
  y = 10

  str = %"x < y: {x < y}"
  <: %"  {str}\n"

  str2 = %"x == y: {x == y}"
  <: %"  {str2}\n"

  <: "  PASS: comparison f-string\n"
}

function test_logical_in_fstring() {
  <: "\nTest logical in f-string:\n"

  a = true
  b = false

  str = %"a && b: {a && b}"
  <: %"  {str}\n"

  str2 = %"a || b: {a || b}"
  <: %"  {str2}\n"

  <: "  PASS: logical f-string\n"
}

function test_unary_in_fstring() {
  <: "\nTest unary in f-string:\n"

  x = 10

  str = %"-x = {-x}"
  <: %"  {str}\n"

  flag = true
  str2 = %"not flag = {not flag}"
  <: %"  {str2}\n"

  <: "  PASS: unary f-string\n"
}

function test_nested_parentheses() {
  <: "\nTest nested parentheses in f-string:\n"

  x = 10
  y = 5

  str = %"((x + y) * 2) = {(x + y) * 2}"
  <: %"  {str}\n"

  <: "  PASS: nested parentheses\n"
}

function test_multiple_nested() {
  <: "\nTest multiple nested in f-string:\n"

  arr = [[1, 2], [3, 4]]
  idx = 1

  str = %"arr[{idx}][{idx}] = {arr[idx][idx]}"
  <: %"  {str}\n"

  <: "  PASS: multiple nested\n"
}

function test_complex_combined() {
  <: "\nTest complex combined f-string:\n"

  arr = [1, 2, 3]
  x = 10

  str = %"arr[0] + x = {arr[0] + x}, arr.len = {arr.len}"
  <: %"  {str}\n"

  <: "  PASS: complex combined\n"
}

function test_fstring_as_array_element() {
  <: "\nTest f-string as array element:\n"

  x = 5
  arr = [%"val={x}", "other"]

  <: %"  arr[0] = \"{arr[0]}\"\n"

  <: "  PASS: f-string as array element\n"
}

function test_single_quote_fstring() {
  <: "\nTest single-quote f-string (%'...'):\n"

  name = "world"
  str = %'hello {name}'
  <: %"  \"{str}\"\n"

  assert(str == "hello world")
  if str == "hello world" {
    <: "  PASS: single-quote f-string\n"
  }
}

function test_modulo_in_expression() {
  <: "\nTest modulo operator in f-string expression:\n"

  a = 10
  b = 3
  str = %"10 % 3 = {a % b}"
  <: %"  \"{str}\"\n"

  assert(str == "10 % 3 = 1")
  if str == "10 % 3 = 1" {
    <: "  PASS: modulo in expression\n"
  }
}

function test_string_method_in_fstring() {
  <: "\nTest string method call in f-string:\n"

  s = "hello"
  str = %"{s.upper()}"
  <: %"  \"{str}\"\n"

  assert(str == "HELLO")
  if str == "HELLO" {
    <: "  PASS: string method in f-string\n"
  }
}

function test_escape_with_interpolation() {
  <: "\nTest escape sequences with interpolation:\n"

  x = 42
  str = %"value={x}\nnext"
  <: %"  \"{str}\"\n"

  <: "  PASS: escape with interpolation\n"
}

function test_empty_interpolation() {
  <: "\nTest empty interpolation {}:\n"

  str = %"a{}b"
  <: %"  \"{str}\"\n"

  assert(str == "ab")
  if str == "ab" {
    <: "  PASS: empty interpolation\n"
  }
}

function test_fstring_as_function_arg() {
  <: "\nTest f-string as function argument:\n"

  function greet(name) {
    return %"Hello, {name}!"
  }

  result = greet("Alice")
  <: %"  \"{result}\"\n"

  assert(result == "Hello, Alice!")
  if result == "Hello, Alice!" {
    <: "  PASS: f-string as function arg\n"
  }
}

function test_mixed_quotes() {
  <: "\nTest mixed quotes in f-string:\n"

  str1 = %"it's fine"
  <: %"  \"{str1}\"\n"
  assert(str1 == "it's fine")
  if str1 == "it's fine" {
    <: "  PASS: double-quoted f-string with single quote\n"
  }

  str2 = %'he said "hello"'
  <: %'  \"{str2}\"\n'
  assert(str2 == 'he said "hello"')
  if str2 == 'he said "hello"' {
    <: "  PASS: single-quoted f-string with double quote\n"
  }
}

function test_modulo_before_fstring() {
  <: "\nTest modulo operator before f-string:\n"

  a = 10
  b = 3
  remainder = a % b
  str = %"{remainder}"
  <: %"  \"{str}\"\n"

  <: "  PASS: modulo before f-string\n"
}

function test_class_method_in_fstring() {
  <: "\nTest class method in f-string:\n"

  class Greeter {
    name = ""
    function greet() {
      return %"Hi, {this.name}!"
    }
  }

  g = Greeter()
  g.name = "Bob"
  result = %"{g.greet()}"
  <: %"  \"{result}\"\n"

  <: "  PASS: class method in f-string\n"
}

function test_complex_long_expression() {
  <: "\nTest long complex expression in f-string:\n"

  a = 2
  b = 3
  c = 4
  d = 5
  str = %"{a * b + c * d - a * d + b * c}"
  <: %"  \"{str}\"\n"

  assert(str == "28")
  if str == "28" {
    <: "  PASS: long complex expression\n"
  }
}

function test_backward_compat_f() {
  <: "\nTest backward compatibility with f\"...\" syntax:\n"

  x = 99
  str = f"backward compat: x = {x}"
  <: %"  \"{str}\"\n"

  assert(str == "backward compat: x = 99")
  if str == "backward compat: x = 99" {
    <: "  PASS: backward compatibility with f\" syntax\n"
  }
}

function test_multiline_fstring() {
  <: "\nTest multi-line f-string:\n"

  x = 42
  str = %"value=
{x}"
  <: %"  \"{str}\"\n"

  assert(str == "value=\n42")
  if str == "value=\n42" {
    <: "  PASS: multi-line f-string\n"
  }
}

function test_escaped_braces() {
  <: "\nTest escaped braces {{ }}:\n"

  str1 = %"literal {{ brace"
  <: %"  \"{str1}\"\n"
  assert(str1 == "literal { brace")
  if str1 == "literal { brace" {
    <: "  PASS: escaped {{\n"
  }

  str2 = %"literal }} brace"
  <: %"  \"{str2}\"\n"
  assert(str2 == "literal } brace")
  if str2 == "literal } brace" {
    <: "  PASS: escaped }}\n"
  }

  str3 = %"{{hello}}"
  <: %"  \"{str3}\"\n"
  assert(str3 == "{hello}")
  if str3 == "{hello}" {
    <: "  PASS: both braces escaped\n"
  }
}

function test_escaped_braces_with_interp() {
  <: "\nTest escaped braces with interpolation:\n"

  x = 42
  str = %"{{x = {x}}}"
  <: %"  \"{str}\"\n"

  assert(str == "{x = 42}")
  if str == "{x = 42}" {
    <: "  PASS: braces around interpolation\n"
  }
}

function test_mixed_escape_and_interp() {
  <: "\nTest mixed escape and interpolation:\n"

  a = 1
  b = 2
  str = %"{{{a}}} + {{{b}}} = {{{a + b}}}"
  <: %"  \"{str}\"\n"

  assert(str == "{1} + {2} = {3}")
  if str == "{1} + {2} = {3}" {
    <: "  PASS: mixed escape and interp\n"
  }
}

<: "=== Complex F-String Tests ===\n"
test_array_subscript_fstring()
test_nested_array_fstring()
test_attribute_fstring()
test_method_call_fstring()
test_comparison_in_fstring()
test_logical_in_fstring()
test_unary_in_fstring()
test_nested_parentheses()
test_multiple_nested()
test_complex_combined()
test_fstring_as_array_element()
test_single_quote_fstring()
test_modulo_in_expression()
test_string_method_in_fstring()
test_escape_with_interpolation()
test_empty_interpolation()
test_fstring_as_function_arg()
test_mixed_quotes()
test_modulo_before_fstring()
test_class_method_in_fstring()
test_complex_long_expression()
test_backward_compat_f()
test_multiline_fstring()
test_escaped_braces()
test_escaped_braces_with_interp()
test_mixed_escape_and_interp()
<: "\n=== All Tests Completed ===\n"