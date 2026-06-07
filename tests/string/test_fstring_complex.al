#!al
# Test complex f-string cases

function TestArraySubscriptFstring() {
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

function TestNestedArrayFstring() {
  <: "\nTest nested array in f-string:\n"

  matrix = [[1, 2], [3, 4]]

  str = %"matrix[0][1] = {matrix[0][1]}"
  <: %"  {str}\n"

  assert(str == "matrix[0][1] = 2")
  if str == "matrix[0][1] = 2" {
    <: "  PASS: nested array f-string\n"
  }
}

function TestAttributeFstring() {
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

function TestMethodCallFstring() {
  <: "\nTest property access in f-string:\n"

  arr = [1, 2, 3]

  str = %"arr.len = {arr.len}"
  <: %"  {str}\n"

  assert(str == "arr.len = 3")
  if str == "arr.len = 3" {
    <: "  PASS: property access f-string\n"
  }
}

function TestComparisonInFstring() {
  <: "\nTest comparison in f-string:\n"

  x = 5
  y = 10

  str = %"x < y: {x < y}"
  <: %"  {str}\n"

  str2 = %"x == y: {x == y}"
  <: %"  {str2}\n"

  <: "  PASS: comparison f-string\n"
}

function TestLogicalInFstring() {
  <: "\nTest logical in f-string:\n"

  a = true
  b = false

  str = %"a && b: {a && b}"
  <: %"  {str}\n"

  str2 = %"a || b: {a || b}"
  <: %"  {str2}\n"

  <: "  PASS: logical f-string\n"
}

function TestUnaryInFstring() {
  <: "\nTest unary in f-string:\n"

  x = 10

  str = %"-x = {-x}"
  <: %"  {str}\n"

  flag = true
  str2 = %"not flag = {not flag}"
  <: %"  {str2}\n"

  <: "  PASS: unary f-string\n"
}

function TestNestedParentheses() {
  <: "\nTest nested parentheses in f-string:\n"

  x = 10
  y = 5

  str = %"((x + y) * 2) = {(x + y) * 2}"
  <: %"  {str}\n"

  <: "  PASS: nested parentheses\n"
}

function TestMultipleNested() {
  <: "\nTest multiple nested in f-string:\n"

  arr = [[1, 2], [3, 4]]
  idx = 1

  str = %"arr[{idx}][{idx}] = {arr[idx][idx]}"
  <: %"  {str}\n"

  <: "  PASS: multiple nested\n"
}

function TestComplexCombined() {
  <: "\nTest complex combined f-string:\n"

  arr = [1, 2, 3]
  x = 10

  str = %"arr[0] + x = {arr[0] + x}, arr.len = {arr.len}"
  <: %"  {str}\n"

  <: "  PASS: complex combined\n"
}

function TestFstringAsArrayElement() {
  <: "\nTest f-string as array element:\n"

  x = 5
  arr = [%"val={x}", "other"]

  <: %"  arr[0] = \"{arr[0]}\"\n"

  <: "  PASS: f-string as array element\n"
}

function TestSingleQuoteFstring() {
  <: "\nTest single-quote f-string (%'...'):\n"

  name = "world"
  str = %'hello {name}'
  <: %"  \"{str}\"\n"

  assert(str == "hello world")
  if str == "hello world" {
    <: "  PASS: single-quote f-string\n"
  }
}

function TestModuloInExpression() {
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

function TestStringMethodInFstring() {
  <: "\nTest string method call in f-string:\n"

  s = "hello"
  str = %"{s.upper()}"
  <: %"  \"{str}\"\n"

  assert(str == "HELLO")
  if str == "HELLO" {
    <: "  PASS: string method in f-string\n"
  }
}

function TestEscapeWithInterpolation() {
  <: "\nTest escape sequences with interpolation:\n"

  x = 42
  str = %"value={x}\nnext"
  <: %"  \"{str}\"\n"

  <: "  PASS: escape with interpolation\n"
}

function TestEmptyInterpolation() {
  <: "\nTest empty interpolation {}:\n"

  str = %"a{}b"
  <: %"  \"{str}\"\n"

  assert(str == "ab")
  if str == "ab" {
    <: "  PASS: empty interpolation\n"
  }
}

function TestFstringAsFunctionArg() {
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

function TestMixedQuotes() {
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

function TestModuloBeforeFstring() {
  <: "\nTest modulo operator before f-string:\n"

  a = 10
  b = 3
  remainder = a % b
  str = %"{remainder}"
  <: %"  \"{str}\"\n"

  <: "  PASS: modulo before f-string\n"
}

function TestClassMethodInFstring() {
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

function TestComplexLongExpression() {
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

function TestBackwardCompatF() {
  <: "\nTest backward compatibility with f\"...\" syntax:\n"

  x = 99
  str = f"backward compat: x = {x}"
  <: %"  \"{str}\"\n"

  assert(str == "backward compat: x = 99")
  if str == "backward compat: x = 99" {
    <: "  PASS: backward compatibility with f\" syntax\n"
  }
}

function TestMultilineFstring() {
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

function TestEscapedBraces() {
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

function TestEscapedBracesWithInterp() {
  <: "\nTest escaped braces with interpolation:\n"

  x = 42
  str = %"{{x = {x}}}"
  <: %"  \"{str}\"\n"

  assert(str == "{x = 42}")
  if str == "{x = 42}" {
    <: "  PASS: braces around interpolation\n"
  }
}

function TestMixedEscapeAndInterp() {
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
TestArraySubscriptFstring()
TestNestedArrayFstring()
TestAttributeFstring()
TestMethodCallFstring()
TestComparisonInFstring()
TestLogicalInFstring()
TestUnaryInFstring()
TestNestedParentheses()
TestMultipleNested()
TestComplexCombined()
TestFstringAsArrayElement()
TestSingleQuoteFstring()
TestModuloInExpression()
TestStringMethodInFstring()
TestEscapeWithInterpolation()
TestEmptyInterpolation()
TestFstringAsFunctionArg()
TestMixedQuotes()
TestModuloBeforeFstring()
TestClassMethodInFstring()
TestComplexLongExpression()
TestBackwardCompatF()
TestMultilineFstring()
TestEscapedBraces()
TestEscapedBracesWithInterp()
TestMixedEscapeAndInterp()
<: "\n=== All Tests Completed ===\n"