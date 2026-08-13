#!al
# Test list append via += and + operators

function TestAppendAugassign() {
  <: "Test += append element:\n"

  lst = [1, 2, 3]
  lst += 4
  <: %"  lst[3] = {lst[3]}\n"
  <: %"  lst.len = {lst.len}\n"

  assert(lst[3] == 4 && lst.len == 4)
  if lst[3] == 4 && lst.len == 4 {
    <: "  PASS: += append element\n"
  }
}

function TestAppendBinaryNew() {
  <: "\nTest + creates new list (original unchanged):\n"

  lst = [1, 2]
  new = lst + 3
  <: %"  lst.len = {lst.len}\n"
  <: %"  new.len = {new.len}\n"
  <: %"  new[2] = {new[2]}\n"

  assert(lst.len == 2 && new.len == 3 && new[2] == 3)
  if lst.len == 2 && new.len == 3 && new[2] == 3 {
    <: "  PASS: + creates new list\n"
  }
}

function TestAppendTwice() {
  <: "\nTest append multiple elements:\n"

  lst = [1]
  lst += 2
  lst += 3
  <: %"  lst[0] = {lst[0]}\n"
  <: %"  lst[1] = {lst[1]}\n"
  <: %"  lst[2] = {lst[2]}\n"

  assert(lst[0] == 1 && lst[1] == 2 && lst[2] == 3)
  if lst[0] == 1 && lst[1] == 2 && lst[2] == 3 {
    <: "  PASS: multiple appends\n"
  }
}

function TestAppendToEmpty() {
  <: "\nTest append to empty list:\n"

  lst = []
  lst += 42
  <: %"  lst[0] = {lst[0]}\n"
  <: %"  lst.len = {lst.len}\n"

  assert(lst[0] == 42 && lst.len == 1)
  if lst[0] == 42 && lst.len == 1 {
    <: "  PASS: append to empty\n"
  }
}

function TestAppendDifferentTypes() {
  <: "\nTest append different types:\n"

  lst = [1]
  lst += "hello"
  <: %"  lst[1] = {lst[1]}\n"

  lst += true
  <: %"  lst[2] = {lst[2]}\n"

  lst += 3.14
  <: %"  lst[3] = {lst[3]}\n"

  assert(lst.len == 4 && lst[3] == 3.14)
  if lst.len == 4 && lst[3] == 3.14 {
    <: "  PASS: append different types\n"
  }
}

function TestListConcatViaPlus() {
  <: "\nTest list + list concatenation:\n"

  lst1 = [1, 2]
  lst2 = [3, 4]
  result = lst1 + lst2
  <: %"  result[0] = {result[0]}\n"
  <: %"  result[1] = {result[1]}\n"
  <: %"  result[2] = {result[2]}\n"
  <: %"  result[3] = {result[3]}\n"
  <: %"  result.len = {result.len}\n"

  assert(result[0] == 1 && result[1] == 2 && result[2] == 3 && result[3] == 4 && result.len == 4)
  if result[0] == 1 && result[1] == 2 && result[2] == 3 && result[3] == 4 && result.len == 4 {
    <: "  PASS: list concatenation\n"
  }

  <: %"  lst1.len (unchanged) = {lst1.len}\n"
  assert(lst1.len == 2)
  if lst1.len == 2 {
    <: "  PASS: list1 unchanged after concat\n"
  }
}

<: "=== List Append Tests ===\n"
TestAppendAugassign()
TestAppendBinaryNew()
TestAppendTwice()
TestAppendToEmpty()
TestAppendDifferentTypes()
TestListConcatViaPlus()
<: "\n=== All Tests Completed ===\n"
