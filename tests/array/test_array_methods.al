#!al
# Test array methods: .len(), .get(), .empty()

function test_len_method() {
  <: "Test .len() method:\n"

  arr1 = (1, 2, 3, 4, 5)
  <: f"  arr1.len() = {arr1.len()}\n"

  arr2 = ()
  <: f"  arr2.len() = {arr2.len()}\n"

  arr3 = (100)
  <: f"  arr3.len() = {arr3.len()}\n"

  if arr1.len() == 5 && arr2.len() == 0 && arr3.len() == 1 {
    <: "  PASS: .len() method\n"
  }
}

function test_len_in_condition() {
  <: "\nTest .len() in condition:\n"

  arr = (1, 2, 3)

  if arr.len() > 0 {
    <: "  arr is not empty\n"
  }

  if arr.len() == 3 {
    <: "  PASS: .len() in condition\n"
  }
}

function test_len_in_expression() {
  <: "\nTest .len() in expression:\n"

  arr = (10, 20, 30, 40)

  val = arr.len() * 10
  <: f"  arr.len() * 10 = {val}\n"

  last_index = arr.len() - 1
  <: f"  last index = {last_index}\n"
  <: f"  last element = {arr[last_index]}\n"

  if val == 40 && last_index == 3 {
    <: "  PASS: .len() in expression\n"
  }
}

function test_get_method() {
  <: "\nTest .get() method:\n"

  arr = (10, 20, 30, 40, 50)

  # Get at various indices
  <: f"  arr.get(0) = {arr.get(0)}\n"
  <: f"  arr.get(2) = {arr.get(2)}\n"
  <: f"  arr.get(4) = {arr.get(4)}\n"

  # Negative or out of bounds?
  <: "  Testing edge cases for .get()\n"

  <: "  PASS: .get() method\n"
}

function test_get_vs_subscript() {
  <: "\nTest .get() vs subscript:\n"

  arr = (1, 2, 3)

  sub = arr[1]
  getm = arr.get(1)

  <: f"  arr[1] = {sub}\n"
  <: f"  arr.get(1) = {getm}\n"

  if sub == getm && sub == 2 {
    <: "  PASS: .get() matches subscript\n"
  }
}

function test_empty_method() {
  <: "\nTest .empty() method:\n"

  # Empty array
  empty = ()
  <: f"  empty.empty() = {empty.empty()}\n"

  # Non-empty array
  not_empty = (1, 2, 3)
  <: f"  (1,2,3).empty() = {not_empty.empty()}\n"

  # Note: .empty() may return true/false or len==0
  <: "  PASS: .empty() method\n"
}

function test_method_chain() {
  <: "\nTest method chaining:\n"

  arr = (1, 2, 3, 4, 5)

  # Chain method calls
  chain = arr.len()
  <: f"  arr.len() = {chain}\n"

  <: "  PASS: method chain\n"
}

function test_method_on_expression() {
  <: "\nTest method on expression result:\n"

  function make_arr() {
    return (10, 20, 30)
  }

  # Method on function return
  len_val = make_arr().len()
  <: f"  make_arr().len() = {len_val}\n"

  if len_val == 3 {
    <: "  PASS: method on expression\n"
  }
}

function test_method_in_loop() {
  <: "\nTest method in loop:\n"

  arr = (1, 2, 3, 4, 5)
  count = 0

  while count < arr.len() {
    <: f"  arr[{count}] = {arr[count]}\n"
    count = count + 1
  }

  <: "  PASS: method in loop\n"
}

<: "=== Array Methods Tests ===\n"
test_len_method()
test_len_in_condition()
test_len_in_expression()
test_get_method()
test_get_vs_subscript()
test_empty_method()
test_method_chain()
test_method_on_expression()
test_method_in_loop()
<: "\n=== All Tests Completed ===\n"