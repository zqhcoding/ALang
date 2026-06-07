#!al
# Test compile-time type inference errors (negative tests)
# These should produce compile-time errors

function TestIntStrMismatch() {
  x : int = "hello"
  <: "PASS\n"
}

function TestStrIntMismatch() {
  x : str = 42
  <: "PASS\n"
}

function TestFloatBoolMismatch() {
  x : float = true
  <: "PASS\n"
}

function TestBoolIntMismatch() {
  x : bool = 1
  <: "PASS\n"
}

function TestListStrWithInt() {
  x : list[str] = [1, 2, 3]
  <: "PASS\n"
}

function TestListIntWithStr() {
  x : list[int] = ["a", "b"]
  <: "PASS\n"
}

function TestPostfixMismatch() {
  x = "hello" : int
  <: "PASS\n"
}

TestIntStrMismatch()
TestStrIntMismatch()
TestFloatBoolMismatch()
TestBoolIntMismatch()
TestListStrWithInt()
TestListIntWithStr()
TestPostfixMismatch()
<: "All done\n"
