#!al
# Test path + symbol import: import dir/module.symbol

import modules/utils/math.PI
import modules/utils/math.add as add_func

function test_path_symbol_import() {
  <: "Test path + symbol import:\n"

  <: f"  PI = {PI}\n"
  <: f"  add_func(2, 3) = {add_func(2, 3)}\n"

  assert(PI == 3.14159 && add_func(2, 3) == 5)
  if PI == 3.14159 && add_func(2, 3) == 5 {
    <: "  PASS: path + symbol import\n"
  }
}

<: "=== Path + Symbol Import Tests ===\n"
test_path_symbol_import()
<: "\n=== All Tests Completed ===\n"