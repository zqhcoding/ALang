#!al
# Test basic path import: import dir/module

import modules/utils/math

function TestBasicPathImport() {
  <: "Test basic path import:\n"

  <: %"  math.PI = {math.PI}\n"
  <: %"  math.VERSION = {math.VERSION}\n"
  <: %"  math.add(2, 3) = {math.add(2, 3)}\n"
  <: %"  math.subtract(5, 2) = {math.subtract(5, 2)}\n"

  assert(math.add(2, 3) == 5)
  if math.add(2, 3) == 5 {
    <: "  PASS: basic path import\n"
  }
}

<: "=== Path Import Tests ===\n"
TestBasicPathImport()
<: "\n=== All Tests Completed ===\n"