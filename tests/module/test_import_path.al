#!al
# Test basic path import: import dir/module

import modules/utils/math

function test_basic_path_import() {
  <: "Test basic path import:\n"

  <: f"  math.PI = {math.PI}\n"
  <: f"  math.VERSION = {math.VERSION}\n"
  <: f"  math.add(2, 3) = {math.add(2, 3)}\n"
  <: f"  math.subtract(5, 2) = {math.subtract(5, 2)}\n"

  assert(math.add(2, 3) == 5)
  if math.add(2, 3) == 5 {
    <: "  PASS: basic path import\n"
  }
}

<: "=== Path Import Tests ===\n"
test_basic_path_import()
<: "\n=== All Tests Completed ===\n"