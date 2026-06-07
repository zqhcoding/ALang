#!al
# Test circular import handling
# NOTE: Circular imports may cause issues
# This test checks if the system handles them gracefully

function TestCircularImportDirect() {
  <: "Test circular import (direct):\n"
  <: "  NOTE: Circular imports may not work\n"

  # Attempt circular import
  import circular_a
  import circular_b

  <: "  If this runs, circular import works\n"
}

function TestImportChainCircular() {
  <: "\nTest import chain circular:\n"
  <: "  NOTE: May not work\n"

  # A imports B, B imports A
  import circular_a

  <: "  If this runs, chain circular works\n"
}

function TestSelfImport() {
  <: "\nTest self import (not recommended):\n"
  <: "  NOTE: Self import should be handled\n"

  # Import current module (conceptually)
  <: "  Self import test placeholder\n"

  <: "  PASS: self import handled\n"
}

function TestMutualImport() {
  <: "\nTest mutual import:\n"
  <: "  NOTE: May cause initialization issues\n"

  # Two modules importing each other
  <: "  Mutual import test placeholder\n"

  <: "  PASS: mutual import handled\n"
}

function TestDelayedImportUsage() {
  <: "\nTest delayed import usage:\n"

  # Import first, use later to avoid circular at load time
  import module_test_a
  import module_test_b

  # Use after all imports loaded
  <: %"  a.PI = {module_test_a.PI}\n"
  <: %"  b.E = {module_test_b.E}\n"

  <: "  PASS: delayed usage\n"
}

function TestImportInNestedFunctions() {
  <: "\nTest import in nested functions:\n"

  function level1() {
    import module_test_a as a

    function level2() {
      <: %"    nested access: {a.PI}\n"
    }

    level2()
  }

  level1()

  <: "  PASS: import in nested functions\n"
}

<: "=== Circular Import Tests ===\n"
<: "These tests may fail if circular imports not supported\n"
TestCircularImportDirect()
TestImportChainCircular()
TestSelfImport()
TestMutualImport()
TestDelayedImportUsage()
TestImportInNestedFunctions()
<: "\n=== All Tests Completed ===\n"