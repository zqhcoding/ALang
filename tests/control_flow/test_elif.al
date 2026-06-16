#!al
# Test elif keyword support (equivalent to else if)

function TestElifBasic() {
  <: "Test elif basic:\n"

  grade = 85
  if grade >= 90 {
    <: "  A\n"
    assert(false)
  } elif grade >= 80 {
    <: "  B\n"
  } elif grade >= 70 {
    <: "  C\n"
    assert(false)
  } else {
    <: "  F\n"
    assert(false)
  }
  <: "  PASS: elif works\n"
}

function TestElifAllBranches() {
  <: "\nTest elif all branches:\n"

  # First branch
  val = 100
  if val == 100 {
    <: "  first branch\n"
  } elif val == 50 {
    <: "  second branch\n"
    assert(false)
  } elif val == 25 {
    <: "  third branch\n"
    assert(false)
  } else {
    <: "  else branch\n"
    assert(false)
  }
  <: "  PASS: first branch\n"

  # Second branch
  val = 50
  if val == 100 {
    <: "  first branch\n"
    assert(false)
  } elif val == 50 {
    <: "  second branch\n"
  } elif val == 25 {
    <: "  third branch\n"
    assert(false)
  } else {
    <: "  else branch\n"
    assert(false)
  }
  <: "  PASS: second branch\n"

  # Third branch
  val = 25
  if val == 100 {
    <: "  first branch\n"
    assert(false)
  } elif val == 50 {
    <: "  second branch\n"
    assert(false)
  } elif val == 25 {
    <: "  third branch\n"
  } else {
    <: "  else branch\n"
    assert(false)
  }
  <: "  PASS: third branch\n"

  # Else branch
  val = 0
  if val == 100 {
    <: "  first branch\n"
    assert(false)
  } elif val == 50 {
    <: "  second branch\n"
    assert(false)
  } elif val == 25 {
    <: "  third branch\n"
    assert(false)
  } else {
    <: "  else branch\n"
  }
  <: "  PASS: else branch\n"
}

function TestElifNoElse() {
  <: "\nTest elif without else:\n"

  x = 5
  if x == 0 {
    <: "  zero\n"
    assert(false)
  } elif x == 5 {
    <: "  five\n"
  } elif x == 10 {
    <: "  ten\n"
    assert(false)
  }
  <: "  PASS: elif without else\n"

  # No branch matches
  y = 99
  if y == 0 {
    <: "  zero\n"
    assert(false)
  } elif y == 5 {
    <: "  five\n"
    assert(false)
  } elif y == 10 {
    <: "  ten\n"
    assert(false)
  }
  <: "  PASS: no branch matches (skip all)\n"
}

function TestElifMixedWithElseIf() {
  <: "\nTest elif mixed with else if:\n"

  score = 75
  if score >= 90 {
    <: "  A\n"
    assert(false)
  } else if score >= 80 {
    <: "  B\n"
    assert(false)
  } elif score >= 70 {
    <: "  C\n"
  } else if score >= 60 {
    <: "  D\n"
    assert(false)
  } else {
    <: "  F\n"
    assert(false)
  }
  <: "  PASS: mixed else if and elif\n"
}

function TestElifNested() {
  <: "\nTest nested elif:\n"

  outer = 5
  if outer == 5 {
    inner = 3
    if inner == 1 {
      <: "  inner 1\n"
      assert(false)
    } elif inner == 3 {
      <: "  inner 3\n"
    } else {
      <: "  inner else\n"
      assert(false)
    }
  } elif outer == 10 {
    <: "  outer 10\n"
    assert(false)
  }
  <: "  PASS: nested elif\n"
}

function TestElifEmptyBody() {
  <: "\nTest elif with empty body:\n"

  flag = false
  if flag {
    <: "  flag true\n"
    assert(false)
  } elif true {
    # empty body
  } else {
    <: "  flag false\n"
    assert(false)
  }
  <: "  PASS: elif empty body\n"
}

<: "=== Elif Tests ===\n"
TestElifBasic()
TestElifAllBranches()
TestElifNoElse()
TestElifMixedWithElseIf()
TestElifNested()
TestElifEmptyBody()
<: "\n=== All Tests Completed ===\n"
