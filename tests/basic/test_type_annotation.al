#!al
# Test explicit type annotation syntax

function test_int_annotation() {
  <: "Test int type annotation:\n"

  # Explicit int annotation
  x = 10 : int
  <: %"  x = 10 : int => {x}\n"

  y = 20 : int
  <: %"  y = 20 : int => {y}\n"

  sum = x + y
  <: %"  sum = {sum}\n"

  assert(sum == 30)
  if sum == 30 {
    <: "  PASS: int annotation works\n"
  }
}

function test_float_annotation() {
  <: "\nTest float type annotation:\n"

  # Explicit float annotation
  f1 = 3.14 : float
  <: %"  f1 = 3.14 : float => {f1}\n"

  f2 = 2.71 : float
  <: %"  f2 = 2.71 : float => {f2}\n"

  diff = f1 - f2
  <: %"  diff = {diff}\n"

  assert(diff > 0)
  if diff > 0 {
    <: "  PASS: float annotation works\n"
  }
}

function test_annotation_with_expression() {
  <: "\nTest annotation with expression:\n"

  # Annotation after expression
  expr_val = 5 * 10 : int
  <: %"  expr_val = 5 * 10 : int => {expr_val}\n"

  expr_float = 1.5 + 2.5 : float
  <: %"  expr_float = 1.5 + 2.5 : float => {expr_float}\n"

  assert(expr_val == 50)
  if expr_val == 50 {
    <: "  PASS: annotation with expression works\n"
  }
}

function test_annotation_in_function() {
  <: "\nTest annotation in function:\n"

  function annotated_params(a : int, b : int) {
    return a + b
  }

  result = annotated_params(5, 10)
  <: %"  annotated_params(5, 10) = {result}\n"

  assert(result == 15)
  if result == 15 {
    <: "  PASS: annotation in function works\n"
  }
}

<: "=== Type Annotation Tests ===\n"
test_int_annotation()
test_float_annotation()
test_annotation_with_expression()
test_annotation_in_function()
<: "\n=== All Tests Completed ===\n"