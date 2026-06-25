#!al
# Test mixed-type comparisons: different Slot types should not crash
# (Regression test for COMPARE_OP throwing "Unexcepted constant")

function TestIntString() {
  <: "Test int vs string:\n"

  r1 = 5 != "auto"
  assert(r1 == true)
  if r1 { <: "  PASS: 5 != \"auto\" is true\n" }

  r2 = 5 == "auto"
  assert(r2 == false)
  if r2 == false { <: "  PASS: 5 == \"auto\" is false\n" }

  r3 = "auto" != 5
  assert(r3 == true)
  if r3 { <: "  PASS: \"auto\" != 5 is true\n" }

  r4 = "auto" == 5
  assert(r4 == false)
  if r4 == false { <: "  PASS: \"auto\" == 5 is false\n" }
}

function TestIntStringIf() {
  <: "\nTest int vs string in if conditions:\n"

  x = 5
  if x != "auto" {
    <: "  PASS: if x != \"auto\" with x=5 executes (no crash)\n"
  }
  if x == "auto" {
    <: "  FAIL: should not reach here\n"
  } else {
    <: "  PASS: if x == \"auto\" else branch executes (no crash)\n"
  }

  y = "auto"
  if y != 5 {
    <: "  PASS: if \"auto\" != 5 executes (no crash)\n"
  }
  if y == 5 {
    <: "  FAIL: should not reach here\n"
  } else {
    <: "  PASS: if \"auto\" == 5 else branch executes (no crash)\n"
  }
}

function TestMixedOrdering() {
  <: "\nTest ordering ops between different types:\n"

  r1 = 5 > "auto"
  assert(r1 == false)
  <: %"  PASS: 5 > \"auto\" = {r1}\n"

  r2 = 5 < "auto"
  assert(r2 == false)
  <: %"  PASS: 5 < \"auto\" = {r2}\n"

  r3 = 5 >= "auto"
  assert(r3 == false)
  <: %"  PASS: 5 >= \"auto\" = {r3}\n"

  r4 = 5 <= "auto"
  assert(r4 == false)
  <: %"  PASS: 5 <= \"auto\" = {r4}\n"
}

function TestFloatMixed() {
  <: "\nTest float vs string:\n"

  r1 = 3.14 != "hello"
  assert(r1 == true)
  if r1 { <: "  PASS: 3.14 != \"hello\" is true\n" }

  r2 = 3.14 == "hello"
  assert(r2 == false)
  if r2 == false { <: "  PASS: 3.14 == \"hello\" is false\n" }
}

function TestBoolMixed() {
  <: "\nTest bool vs int:\n"

  r1 = true != 1
  assert(r1 == true)
  if r1 { <: "  PASS: true != 1 is true\n" }

  r2 = true == 1
  assert(r2 == false)
  if r2 == false { <: "  PASS: true == 1 is false\n" }

  r3 = false != 0
  assert(r3 == true)
  if r3 { <: "  PASS: false != 0 is true\n" }
}

function TestVoidMixed() {
  <: "\nTest void vs int:\n"

  r1 = void != 0
  assert(r1 == true)
  if r1 { <: "  PASS: void != 0 is true\n" }

  r2 = void == 0
  assert(r2 == false)
  if r2 == false { <: "  PASS: void == 0 is false\n" }
}

<: "=== Mixed-Type Comparison Tests ===\n"
TestIntString()
TestIntStringIf()
TestMixedOrdering()
TestFloatMixed()
TestBoolMixed()
TestVoidMixed()
<: "\n=== All Mixed-Type Comparison Tests Completed ===\n"
