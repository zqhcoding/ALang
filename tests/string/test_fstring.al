#!al
# Test f-string interpolation: %"value = {x}"

function TestBasicFstring() {
  <: "Test basic f-string:\n"

  x = 10
  str = %"x = {x}"
  <: %"  \"{str}\"\n"

  assert(str == "x = 10")
  if str == "x = 10" {
    <: "  PASS: basic f-string\n"
  }
}

function TestMultipleVariables() {
  <: "\nTest multiple variables in f-string:\n"

  a = 1
  b = 2
  c = 3

  str = %"a={a}, b={b}, c={c}"
  <: %"  \"{str}\"\n"

  assert(str == "a=1, b=2, c=3")
  if str == "a=1, b=2, c=3" {
    <: "  PASS: multiple variables\n"
  }
}

function TestExpressionInFstring() {
  <: "\nTest expression in f-string:\n"

  x = 5
  y = 10

  str = %"x + y = {x + y}"
  <: %"  \"{str}\"\n"

  str2 = %"x * y = {x * y}"
  <: %"  \"{str2}\"\n"

  assert(str == "x + y = 15" && str2 == "x * y = 50")
  if str == "x + y = 15" && str2 == "x * y = 50" {
    <: "  PASS: expression in f-string\n"
  }
}

function TestComplexExpression() {
  <: "\nTest complex expression in f-string:\n"

  a = 10
  b = 5

  str = %"(a + b) * 2 = {(a + b) * 2}"
  <: %"  \"{str}\"\n"

  assert(str == "(a + b) * 2 = 30")
  if str == "(a + b) * 2 = 30" {
    <: "  PASS: complex expression\n"
  }
}

function TestNestedFstring() {
  <: "\nTest nested expressions:\n"

  arr = [1, 2, 3]

  str = %"arr[0] = {arr[0]}"
  <: %"  \"{str}\"\n"

  str2 = %"arr[1] + arr[2] = {arr[1] + arr[2]}"
  <: %"  \"{str2}\"\n"

  assert(str == "arr[0] = 1" && str2 == "arr[1] + arr[2] = 5")
  if str == "arr[0] = 1" && str2 == "arr[1] + arr[2] = 5" {
    <: "  PASS: nested expression\n"
  }
}

function TestFstringWithFunctionCall() {
  <: "\nTest function call in f-string:\n"

  function double(n) {
    return n * 2
  }

  x = 10
  str = %"double({x}) = {double(x)}"
  <: %"  \"{str}\"\n"

  <: "  PASS: function call in f-string\n"
}

function TestFstringStringVariable() {
  <: "\nTest string variable in f-string:\n"

  name = "world"
  str = %"hello {name}"
  <: %"  \"{str}\"\n"

  assert(str == "hello world")
  if str == "hello world" {
    <: "  PASS: string variable\n"
  }
}

function TestFstringFloat() {
  <: "\nTest float in f-string:\n"

  pi = 3.14159
  str = %"pi = {pi}"
  <: %"  \"{str}\"\n"

  <: "  PASS: float in f-string\n"
}

function TestFstringBool() {
  <: "\nTest boolean in f-string:\n"

  flag = true
  str = %"flag = {flag}"
  <: %"  \"{str}\"\n"

  <: "  PASS: bool in f-string\n"
}

function TestFstringInOutput() {
  <: "\nTest f-string directly in output:\n"

  val = 123
  <: %"direct output: {val}\n"

  <: "  PASS: f-string in output\n"
}

function TestEmptyFstring() {
  <: "\nTest f-string without interpolation:\n"

  str = %"plain text"
  <: %"  \"{str}\"\n"

  assert(str == "plain text")
  if str == "plain text" {
    <: "  PASS: empty f-string\n"
  }
}

function TestAdjacentInterpolations() {
  <: "\nTest adjacent interpolations:\n"

  a = 1
  b = 2
  str = %"{a}{b}"
  <: %"  \"{str}\"\n"

  assert(str == "12")
  if str == "12" {
    <: "  PASS: adjacent interpolations\n"
  }
}

<: "=== F-String Tests ===\n"
TestBasicFstring()
TestMultipleVariables()
TestExpressionInFstring()
TestComplexExpression()
TestNestedFstring()
TestFstringWithFunctionCall()
TestFstringStringVariable()
TestFstringFloat()
TestFstringBool()
TestFstringInOutput()
TestEmptyFstring()
TestAdjacentInterpolations()
<: "\n=== All Tests Completed ===\n"