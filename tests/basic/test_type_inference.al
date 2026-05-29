#!al
# Test compile-time type inference validation (valid cases)

function test_int_annotation() {
  x : int = 42
  assert(x == 42)
}

function test_float_annotation() {
  x : float = 3.14
  assert(x > 3.0)
}

function test_str_annotation() {
  x : str = "hello"
  assert(x == "hello")
}

function test_bool_annotation() {
  x : bool = true
  assert(x == true)
}

function test_list_int_annotation() {
  x : list[int] = [1, 2, 3]
  assert(x[0] == 1)
}

function test_list_str_annotation() {
  x : list[str] = ["a", "b"]
  assert(x[1] == "b")
}

function test_list_wildcard_annotation() {
  x : list[*] = [1, "hello", true]
  assert(x[1] == "hello")
}

function test_void_annotation_accepts_any() {
  x : void = 42
  assert(x == 42)
  y : void = "hello"
  assert(y == "hello")
}

function test_postfix_annotation() {
  x = 42 : int
  assert(x == 42)
  y = "hi" : str
  assert(y == "hi")
  z = [1, 2] : list[int]
  assert(z[0] == 1)
}

test_int_annotation()
test_float_annotation()
test_str_annotation()
test_bool_annotation()
test_list_int_annotation()
test_list_str_annotation()
test_list_wildcard_annotation()
test_void_annotation_accepts_any()
test_postfix_annotation()

<: "All compile-time type inference validation tests passed!\n"
