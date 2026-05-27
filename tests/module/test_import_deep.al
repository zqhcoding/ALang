#!al
# Test deep path import (3+ levels): import a/b/c/d/module

import modules/deep/level1/level2/level3

function test_deep_path_import() {
  <: "Test deep path import (3+ levels):\n"

  <: %"  level3.value = {level3.value}\n"
  <: %"  level3.get_value() = {level3.get_value()}\n"

  assert(level3.value == "deep_level3_value")
  if level3.value == "deep_level3_value" {
    <: "  PASS: deep path import\n"
  }
}

<: "=== Deep Path Import Tests ===\n"
test_deep_path_import()
<: "\n=== All Tests Completed ===\n"