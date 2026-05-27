#!al
# Test eval() intrinsic function

function testEvalBasic() {
  eval("assert(42 == 42)")
  eval("assert(true)")
}

function testEvalIfElse() {
  eval("if true { assert(true) } else { assert(false) }")
}

function testEvalVars() {
  eval("a = 5\nb = 10\nassert(a + b == 15)")
}

function testEvalFunction() {
  eval("function f(x) { return x * x }\nassert(f(5) == 25)")
}

function testEvalNested() {
  eval("function outer() {\n  function inner() {\n    return 99\n  }\n  return inner()\n}\nassert(outer() == 99)")
}

function testEvalString() {
  eval("s = \"hello\"\nassert(s == \"hello\")")
}

function testEvalCrossVar() {
  eval("x = 100")
  eval("y = 200")
  eval("assert(x + y == 300)")
}

function testEvalCrossFunc() {
  eval("function double(x) { return x * 2 }")
  eval("assert(double(21) == 42)")
}

function testEvalMultipleFuncs() {
  eval("function add(a, b) { return a + b }")
  eval("function mul(a, b) { return a * b }")
  eval("assert(add(30, 12) == 42)")
  eval("assert(mul(6, 7) == 42)")
}

function testEvalMixVarFunc() {
  eval("base = 10")
  eval("function scale(x) { return x * 2 }")
  eval("assert(scale(base) == 20)")
}

testEvalBasic()
testEvalIfElse()
testEvalVars()
testEvalFunction()
testEvalNested()
testEvalString()
testEvalCrossVar()
testEvalCrossFunc()
testEvalMultipleFuncs()
testEvalMixVarFunc()

<: "All eval tests passed!\n"
