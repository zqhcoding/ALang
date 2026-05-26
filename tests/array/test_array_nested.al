#!al
# Test nested arrays: [[1,2], [3,4]]

function test_basic_nested_array() {
  <: "Test basic nested array:\n"

  # 2D array
  matrix = [[1, 2], [3, 4]]
  <: f"  matrix = {matrix}\n"
  <: f"  matrix.len = {matrix.len}\n"

  # Access nested element
  row0 = matrix[0]
  <: f"  matrix[0] = {row0}\n"
  <: f"  matrix[0][1] = {matrix[0][1]}\n"

  assert(matrix[0][1] == 2)
  if matrix[0][1] == 2 {
    <: "  PASS: basic nested array\n"
  }
}

function test_3x3_matrix() {
  <: "\nTest 3x3 matrix:\n"

  grid = [[1, 2, 3], [4, 5, 6], [7, 8, 9]]
  <: f"  grid.len = {grid.len}\n"
  <: f"  grid[0].len = {grid[0].len}\n"

  # Access center
  center = grid[1][1]
  <: f"  grid[1][1] = {center}\n"

  # Sum a row
  sum_row0 = grid[0][0] + grid[0][1] + grid[0][2]
  <: f"  sum row 0 = {sum_row0}\n"

  assert(center == 5 && sum_row0 == 6)
  if center == 5 && sum_row0 == 6 {
    <: "  PASS: 3x3 matrix\n"
  }
}

function test_nested_iteration() {
  <: "\nTest nested iteration:\n"

  matrix = [[1, 2], [3, 4]]

  total = 0
  for row : matrix {
    for val : row {
      total = total + val
    }
  }
  <: f"  total sum = {total}\n"

  assert(total == 10)
  if total == 10 {
    <: "  PASS: nested iteration\n"
  }
}

function test_nested_row_access() {
  <: "\nTest nested row access:\n"

  rows = [[10, 20], [30, 40], [50, 60]]

  for i : rows {
    row = i
    <: f"  row = {row}\n"
    <: f"  row.len = {row.len}\n"
  }

  <: "  PASS: nested row access\n"
}

function test_nested_column_extract() {
  <: "\nTest column extraction:\n"

  matrix = [[1, 10], [2, 20], [3, 30]]

  # Extract column 1 (second column)
  col = [matrix[0][1], matrix[1][1], matrix[2][1]]
  <: f"  column 1 = {col}\n"

  col_sum = 0
  for x : col {
    col_sum = col_sum + x
  }
  <: f"  column sum = {col_sum}\n"

  assert(col_sum == 60)
  if col_sum == 60 {
    <: "  PASS: column extract\n"
  }
}

function test_nested_assignment() {
  <: "\nTest nested element assignment:\n"

  matrix = [[0, 0], [0, 0]]

  # Assign to nested element
  matrix[0][0] = 1
  matrix[1][1] = 4

  <: f"  matrix after assign = {matrix}\n"

  assert(matrix[0][0] == 1 && matrix[1][1] == 4)
  if matrix[0][0] == 1 && matrix[1][1] == 4 {
    <: "  PASS: nested assignment\n"
  }
}

function test_triple_nesting() {
  <: "\nTest triple nesting:\n"

  # 3D: list of matrices
  cube = [[[1, 2], [3, 4]], [[5, 6], [7, 8]]]

  <: f"  cube.len = {cube.len}\n"
  <: f"  cube[0] = {cube[0]}\n"
  <: f"  cube[0][0] = {cube[0][0]}\n"
  <: f"  cube[0][0][1] = {cube[0][0][1]}\n"

  assert(cube[0][0][1] == 2)
  if cube[0][0][1] == 2 {
    <: "  PASS: triple nesting\n"
  }
}

function test_nested_as_function_param() {
  <: "\nTest nested array as param:\n"

  function sum_matrix(mat) {
    total = 0
    for row : mat {
      for val : row {
        total = total + val
      }
    }
    return total
  }

  m = [[1, 2], [3, 4]]
  sum = sum_matrix(m)
  <: f"  sum_matrix([[1,2],[3,4]]) = {sum}\n"

  assert(sum == 10)
  if sum == 10 {
    <: "  PASS: nested as param\n"
  }
}

<: "=== Nested Array Tests ===\n"
test_basic_nested_array()
test_3x3_matrix()
test_nested_iteration()
test_nested_row_access()
test_nested_column_extract()
test_nested_assignment()
test_triple_nesting()
test_nested_as_function_param()
<: "\n=== All Tests Completed ===\n"