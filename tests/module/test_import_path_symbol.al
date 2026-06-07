#!al
# Test path + symbol import: import dir/module.symbol

import modules/utils/math.PI
import modules/utils/math.add as addFunc

function TestPathSymbolImport() {
  <: "Test path + symbol import:\n"

  <: %"  PI = {PI}\n"
  <: %"  add_func(2, 3) = {addFunc(2, 3)}\n"

  assert(PI == 3.14159 && addFunc(2, 3) == 5)
  if PI == 3.14159 && addFunc(2, 3) == 5 {
    <: "  PASS: path + symbol import\n"
  }
}

<: "=== Path + Symbol Import Tests ===\n"
TestPathSymbolImport()
<: "\n=== All Tests Completed ===\n"