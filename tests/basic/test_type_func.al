#!al
# Test type() builtin function

function test_type_int() {
  t = type(42)
  assert(t == type(0))
  assert(t != type(""))
  assert(t.name == "int")
}

function test_type_float() {
  t = type(3.14)
  assert(t == type(1.5))
  assert(t.name == "float")
}

function test_type_str() {
  t = type("hello")
  assert(t == type(""))
  assert(t.name == "str")
}

function test_type_bool() {
  t = type(true)
  assert(t == type(false))
  assert(t.name == "bool")
}

function test_type_void() {
  t = type(void)
  assert(t.name == "void")
}

function test_type_list() {
  t = type([1, 2, 3])
  assert(t.name == "list")
  assert(type([]).name == "list")
}

function test_type_set() {
  t = type({1, 2})
  assert(t.name == "set")
  assert(type({}).name == "dict")  # {} is dict, not set
}

function test_type_dict() {
  t = type({"a": 1})
  assert(t.name == "dict")
}

function test_type_compare() {
  assert(type(42) == type(10))
  assert(type(42) != type("hi"))
  assert(type(3.14) == type(1.0))
  assert(type(true) == type(false))
  assert(type("a") != type(1))
}

function test_type_name() {
  assert(type(42).name == "int")
  assert(type(3.14).name == "float")
  assert(type("hi").name == "str")
  assert(type(true).name == "bool")
  assert(type(void).name == "void")
  assert(type([1]).name == "list")
  assert(type({1}).name == "set")
  assert(type({"k": "v"}).name == "dict")
}

test_type_int()
test_type_float()
test_type_str()
test_type_bool()
test_type_void()
test_type_list()
test_type_set()
test_type_dict()
test_type_compare()
test_type_name()

<: "All type() function tests passed!\n"
