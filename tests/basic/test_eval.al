#!al
# Test eval() intrinsic function

function TestEvalBasic() {
  eval("assert(42 == 42)")
  eval("assert(true)")
}

function TestEvalIfElse() {
  eval("if true { assert(true) } else { assert(false) }")
}

function TestEvalVars() {
  eval("a = 5\nb = 10\nassert(a + b == 15)")
}

function TestEvalFunction() {
  eval("function f(x) { return x * x }\nassert(f(5) == 25)")
}

function TestEvalNested() {
  eval("function outer() {\n  function inner() {\n    return 99\n  }\n  return inner()\n}\nassert(outer() == 99)")
}

function TestEvalString() {
  eval("s = \"hello\"\nassert(s == \"hello\")")
}

function TestEvalCrossVar() {
  eval("x = 100")
  eval("y = 200")
  eval("assert(x + y == 300)")
}

function TestEvalCrossFunc() {
  eval("function double(x) { return x * 2 }")
  eval("assert(double(21) == 42)")
}

function TestEvalMultipleFuncs() {
  eval("function add(a, b) { return a + b }")
  eval("function mul(a, b) { return a * b }")
  eval("assert(add(30, 12) == 42)")
  eval("assert(mul(6, 7) == 42)")
}

function TestEvalMixVarFunc() {
  eval("base = 10")
  eval("function scale(x) { return x * 2 }")
  eval("assert(scale(base) == 20)")
}

TestEvalBasic()
TestEvalIfElse()
TestEvalVars()
TestEvalFunction()
TestEvalNested()
TestEvalString()
TestEvalCrossVar()
TestEvalCrossFunc()
TestEvalMultipleFuncs()
TestEvalMixVarFunc()

<: "All eval tests passed!\n"
