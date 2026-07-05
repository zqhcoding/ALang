#!al
# Test basic path import: import dir/module

import modules/utils/math

function TestBasicPathImport() {
  <: "Test basic path import:\n"

  <: %"  math.PI = {math.PI}\n"
  <: %"  math.VERSION = {math.VERSION}\n"
  <: %"  math.Add(2, 3) = {math.Add(2, 3)}\n"
  <: %"  math.Subtract(5, 2) = {math.Subtract(5, 2)}\n"

  assert(math.Add(2, 3) == 5)
  if math.Add(2, 3) == 5 {
    <: "  PASS: basic path import\n"
  }
}

<: "=== Path Import Tests ===\n"
TestBasicPathImport()
<: "\n=== All Tests Completed ===\n"