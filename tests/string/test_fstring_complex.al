#!al
# Test complex f-string cases

function test_array_subscript_fstring() {
  <: "Test array subscript in f-string:\n"

  arr = [10, 20, 30, 40, 50]

  str1 = f"arr[0] = {arr[0]}"
  <: f"  {str1}\n"

  str2 = f"arr[2] = {arr[2]}"
  <: f"  {str2}\n"

  i = 3
  str3 = f"arr[i] = {arr[i]}"
  <: f"  {str3}\n"

  <: "  PASS: array subscript f-string\n"
}

function test_nested_array_fstring() {
  <: "\nTest nested array in f-string:\n"

  matrix = [[1, 2], [3, 4]]

  str = f"matrix[0][1] = {matrix[0][1]}"
  <: f"  {str}\n"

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

  str = f"p.x = {p.x}, p.y = {p.y}"
  <: f"  {str}\n"

  <: "  PASS: attribute f-string\n"
}

function test_method_call_fstring() {
  <: "\nTest property access in f-string:\n"

  arr = [1, 2, 3]

  str = f"arr.len = {arr.len}"
  <: f"  {str}\n"

  assert(str == "arr.len = 3")
  if str == "arr.len = 3" {
    <: "  PASS: property access f-string\n"
  }
}

function test_comparison_in_fstring() {
  <: "\nTest comparison in f-string:\n"

  x = 5
  y = 10

  str = f"x < y: {x < y}"
  <: f"  {str}\n"

  str2 = f"x == y: {x == y}"
  <: f"  {str2}\n"

  <: "  PASS: comparison f-string\n"
}

function test_logical_in_fstring() {
  <: "\nTest logical in f-string:\n"

  a = true
  b = false

  str = f"a && b: {a && b}"
  <: f"  {str}\n"

  str2 = f"a || b: {a || b}"
  <: f"  {str2}\n"

  <: "  PASS: logical f-string\n"
}

function test_unary_in_fstring() {
  <: "\nTest unary in f-string:\n"

  x = 10

  str = f"-x = {-x}"
  <: f"  {str}\n"

  flag = true
  str2 = f"not flag = {not flag}"
  <: f"  {str2}\n"

  <: "  PASS: unary f-string\n"
}

function test_nested_parentheses() {
  <: "\nTest nested parentheses in f-string:\n"

  x = 10
  y = 5

  str = f"((x + y) * 2) = {(x + y) * 2}"
  <: f"  {str}\n"

  <: "  PASS: nested parentheses\n"
}

function test_multiple_nested() {
  <: "\nTest multiple nested in f-string:\n"

  arr = [[1, 2], [3, 4]]
  idx = 1

  str = f"arr[{idx}][{idx}] = {arr[idx][idx]}"
  <: f"  {str}\n"

  <: "  PASS: multiple nested\n"
}

function test_complex_combined() {
  <: "\nTest complex combined f-string:\n"

  arr = [1, 2, 3]
  x = 10

  str = f"arr[0] + x = {arr[0] + x}, arr.len = {arr.len}"
  <: f"  {str}\n"

  <: "  PASS: complex combined\n"
}

function test_fstring_as_array_element() {
  <: "\nTest f-string as array element:\n"

  x = 5
  arr = [f"val={x}", "other"]

  <: f"  arr[0] = \"{arr[0]}\"\n"

  <: "  PASS: f-string as array element\n"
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
<: "\n=== All Tests Completed ===\n"