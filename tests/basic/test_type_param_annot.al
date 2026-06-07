#!al
# Test parameterized type annotations: list[T], list[*], dict[K,V], set[T]

function TestListStrAnnotation() {
  a : list[str] = ["hello", "world"]
  assert(a[0] == "hello")
  assert(a[1] == "world")
}

function TestListIntAnnotation() {
  a : list[int] = [1, 2, 3]
  assert(a[0] == 1)
  assert(a[2] == 3)
}

function TestListWildcard() {
  a : list[*] = [1, "hello", true]
  assert(a[0] == 1)
  assert(a[1] == "hello")
  assert(a[2] == true)
}

function TestListMultiParam() {
  a : list[bool, str, int] = [true, "hi", 42]
  assert(a[0] == true)
  assert(a[1] == "hi")
  assert(a[2] == 42)
}

function TestListNestedDict() {
  a : list[dict] = [{"x": 1}, {"y": 2}]
  assert(a[0]["x"] == 1)
  assert(a[1]["y"] == 2)
}

function TestBareList() {
  b : list = [1, 2, 3]
  assert(b[0] == 1)
}

function TestDictAnnotation() {
  c : dict = {"key": "value"}
  assert(c["key"] == "value")
}

function TestSetAnnotation() {
  s : set = {1, 2, 3}
  assert(s.contains(1))
  assert(s.contains(3))
}

function TestReturnTypeList() : list {
  return [1, 2, 3]
}

function TestReturnTypeInt() : int {
  return 42
}

function TestPostfixAnnotation() {
  a = 5 : int
  assert(a == 5)
  b = "hi" : str
  assert(b == "hi")
}

TestListStrAnnotation()
TestListIntAnnotation()
TestListWildcard()
TestListMultiParam()
TestListNestedDict()
TestBareList()
TestDictAnnotation()
TestSetAnnotation()
assert(TestReturnTypeList()[0] == 1)
assert(TestReturnTypeInt() == 42)
TestPostfixAnnotation()

function TestEmptyListWithAnnotation() {
  a : list[str] = []
  assert(type(a).name == "list")
  b : list[int] = []
  assert(type(b).name == "list")
}

TestEmptyListWithAnnotation()

<: "All parameterized type annotation tests passed!\n"
