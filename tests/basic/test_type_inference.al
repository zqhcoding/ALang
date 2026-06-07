#!al
# Test compile-time type inference validation (valid cases)

function TestIntAnnotation() {
  x : int = 42
  assert(x == 42)
}

function TestFloatAnnotation() {
  x : float = 3.14
  assert(x > 3.0)
}

function TestStrAnnotation() {
  x : str = "hello"
  assert(x == "hello")
}

function TestBoolAnnotation() {
  x : bool = true
  assert(x == true)
}

function TestListIntAnnotation() {
  x : list[int] = [1, 2, 3]
  assert(x[0] == 1)
}

function TestListStrAnnotation() {
  x : list[str] = ["a", "b"]
  assert(x[1] == "b")
}

function TestListWildcardAnnotation() {
  x : list[*] = [1, "hello", true]
  assert(x[1] == "hello")
}

function TestVoidAnnotationAcceptsAny() {
  x : void = 42
  assert(x == 42)
  y : void = "hello"
  assert(y == "hello")
}

function TestPostfixAnnotation() {
  x = 42 : int
  assert(x == 42)
  y = "hi" : str
  assert(y == "hi")
  z = [1, 2] : list[int]
  assert(z[0] == 1)
}

TestIntAnnotation()
TestFloatAnnotation()
TestStrAnnotation()
TestBoolAnnotation()
TestListIntAnnotation()
TestListStrAnnotation()
TestListWildcardAnnotation()
TestVoidAnnotationAcceptsAny()
TestPostfixAnnotation()

<: "All compile-time type inference validation tests passed!\n"
