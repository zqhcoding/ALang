#!al
# Test type() builtin function

function TestTypeInt() {
  t = type(42)
  assert(t == type(0))
  assert(t != type(""))
  assert(t.name == "int")
}

function TestTypeFloat() {
  t = type(3.14)
  assert(t == type(1.5))
  assert(t.name == "float")
}

function TestTypeStr() {
  t = type("hello")
  assert(t == type(""))
  assert(t.name == "str")
}

function TestTypeBool() {
  t = type(true)
  assert(t == type(false))
  assert(t.name == "bool")
}

function TestTypeVoid() {
  t = type(void)
  assert(t.name == "void")
}

function TestTypeList() {
  t = type([1, 2, 3])
  assert(t.name == "list")
  assert(type([]).name == "list")
}

function TestTypeSet() {
  t = type({1, 2})
  assert(t.name == "set")
  assert(type({}).name == "dict")  # {} is dict, not set
}

function TestTypeDict() {
  t = type({"a": 1})
  assert(t.name == "dict")
}

function TestTypeCompare() {
  assert(type(42) == type(10))
  assert(type(42) != type("hi"))
  assert(type(3.14) == type(1.0))
  assert(type(true) == type(false))
  assert(type("a") != type(1))
}

function TestTypeName() {
  assert(type(42).name == "int")
  assert(type(3.14).name == "float")
  assert(type("hi").name == "str")
  assert(type(true).name == "bool")
  assert(type(void).name == "void")
  assert(type([1]).name == "list")
  assert(type({1}).name == "set")
  assert(type({"k": "v"}).name == "dict")
}

TestTypeInt()
TestTypeFloat()
TestTypeStr()
TestTypeBool()
TestTypeVoid()
TestTypeList()
TestTypeSet()
TestTypeDict()
TestTypeCompare()
TestTypeName()

<: "All type() function tests passed!\n"
