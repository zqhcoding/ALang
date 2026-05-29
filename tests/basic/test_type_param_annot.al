#!al
# Test parameterized type annotations: list[T], list[*], dict[K,V], set[T]

function test_list_str_annotation() {
  a : list[str] = ["hello", "world"]
  assert(a[0] == "hello")
  assert(a[1] == "world")
}

function test_list_int_annotation() {
  a : list[int] = [1, 2, 3]
  assert(a[0] == 1)
  assert(a[2] == 3)
}

function test_list_wildcard() {
  a : list[*] = [1, "hello", true]
  assert(a[0] == 1)
  assert(a[1] == "hello")
  assert(a[2] == true)
}

function test_list_multi_param() {
  a : list[bool, str, int] = [true, "hi", 42]
  assert(a[0] == true)
  assert(a[1] == "hi")
  assert(a[2] == 42)
}

function test_list_nested_dict() {
  a : list[dict] = [{"x": 1}, {"y": 2}]
  assert(a[0]["x"] == 1)
  assert(a[1]["y"] == 2)
}

function test_bare_list() {
  b : list = [1, 2, 3]
  assert(b[0] == 1)
}

function test_dict_annotation() {
  c : dict = {"key": "value"}
  assert(c["key"] == "value")
}

function test_set_annotation() {
  s : set = {1, 2, 3}
  assert(s.contains(1))
  assert(s.contains(3))
}

function test_return_type_list() : list {
  return [1, 2, 3]
}

function test_return_type_int() : int {
  return 42
}

function test_postfix_annotation() {
  a = 5 : int
  assert(a == 5)
  b = "hi" : str
  assert(b == "hi")
}

test_list_str_annotation()
test_list_int_annotation()
test_list_wildcard()
test_list_multi_param()
test_list_nested_dict()
test_bare_list()
test_dict_annotation()
test_set_annotation()
assert(test_return_type_list()[0] == 1)
assert(test_return_type_int() == 42)
test_postfix_annotation()

function test_empty_list_with_annotation() {
  a : list[str] = []
  assert(type(a).name == "list")
  b : list[int] = []
  assert(type(b).name == "list")
}

test_empty_list_with_annotation()

<: "All parameterized type annotation tests passed!\n"
