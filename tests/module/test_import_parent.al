#!al
# Test parent directory import: import ../module

# This test imports from modules/parent_test/subdir/child.al which uses ../math

import modules/parent_test/subdir/child

function test_parent_directory_import() {
  <: "Test parent directory import (../):\n"

  <: %"  child.name = {child.name}\n"
  <: %"  child.get_parent_pi() = {child.get_parent_pi()}\n"
  <: %"  child.call_parent_add(3, 4) = {child.call_parent_add(3, 4)}\n"

  assert(child.get_parent_pi() == 3.14159 && child.call_parent_add(3, 4) == 7)
  if child.get_parent_pi() == 3.14159 && child.call_parent_add(3, 4) == 7 {
    <: "  PASS: parent directory import\n"
  }
}

<: "=== Parent Directory Import Tests ===\n"
test_parent_directory_import()
<: "\n=== All Tests Completed ===\n"