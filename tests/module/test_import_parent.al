#!al
# Test parent directory import: import ../module

# This test imports from modules/parent_test/subdir/child.al which uses ../math

import modules/parent_test/subdir/child

function TestParentDirectoryImport() {
  <: "Test parent directory import (../):\n"

  <: %"  child.name = {child.name}\n"
  <: %"  child.get_parent_pi() = {child.GetParentPi()}\n"
  <: %"  child.call_parent_add(3, 4) = {child.CallParentAdd(3, 4)}\n"

  assert(child.GetParentPi() == 3.14159 && child.CallParentAdd(3, 4) == 7)
  if child.GetParentPi() == 3.14159 && child.CallParentAdd(3, 4) == 7 {
    <: "  PASS: parent directory import\n"
  }
}

<: "=== Parent Directory Import Tests ===\n"
TestParentDirectoryImport()
<: "\n=== All Tests Completed ===\n"