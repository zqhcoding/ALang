#!al
# Test eval/exec complex scenarios

# 1. eval return value
function testEvalReturn() {
  result = eval("42")
  assert(result == 42)
  result = eval("3.14")
  assert(result == 3.14)
  result = eval("true")
  assert(result == true)
}

# 2. eval expression result
function testEvalExpr() {
  result = eval("2 + 3 * 4")
  assert(result == 14)
  result = eval("10 / 3 > 2")
  assert(result == true)
}

# 3. exec basic
function testExecBasic() {
  exec("x = 42")
  assert(x == 42)
  exec("x = x + 1")
  assert(x == 43)
}

# 4. exec with multiple statements
function testExecMultiple() {
  exec("a = 10\nb = 20\nc = a + b")
  assert(a == 10)
  assert(b == 20)
  assert(c == 30)
}

# 5. eval inside a function
function doEval(code) {
  return eval(code)
}

function testEvalInFunc() {
  result = doEval("99")
  assert(result == 99)
  doEval("z = 100")
  assert(z == 100)
}

# 6. eval with while loop
function testEvalWhile() {
  eval("i = 0\ns = 0\nwhile i < 5 {\n  s = s + i\n  i = i + 1\n}\nassert(s == 10)")
}

# 7. eval with for loop
function testEvalFor() {
  eval("arr = [1, 2, 3, 4, 5]\nsum = 0\nfor elem : arr {\n  sum = sum + elem\n}\nassert(sum == 15)")
}

# 8. Cross-eval with arrays
function testEvalCrossArray() {
  eval("arr = [10, 20, 30]")
  eval("assert(arr[0] == 10)")
  eval("assert(arr[1] == 20)")
  eval("assert(arr[2] == 30)")
  eval("arr[1] = 99")
  eval("assert(arr[1] == 99)")
}

# 9. eval with dict
function testEvalDict() {
  eval("d = {\"a\": 1, \"b\": 2}")
  eval("assert(d[\"a\"] == 1)")
  eval("assert(d[\"b\"] == 2)")
  eval("d[\"c\"] = 3")
  eval("assert(d[\"c\"] == 3)")
  eval("assert(d.len == 3)")
}

# 10. eval with set
function testEvalSet() {
  eval("s = {1, 2, 3}")
  eval("assert(s.contains(1))")
  eval("assert(not s.contains(4))")
}

# 11. eval with string methods
function testEvalStringMethods() {
  eval("s = \"Hello World\"")
  eval("assert(s.upper() == \"HELLO WORLD\")")
  eval("assert(s.lower() == \"hello world\")")
  eval("assert(s.len == 11)")
}

# 12. eval with slice
function testEvalSlice() {
  eval("arr = [1, 2, 3, 4, 5]")
  eval("sub = arr[1:4]")
  eval("assert(sub[0] == 2)")
  eval("assert(sub[1] == 3)")
  eval("assert(sub[2] == 4)")
  eval("rev = arr[::-1]")
  eval("assert(rev[0] == 5)")
  eval("assert(rev[4] == 1)")
}

# 13. eval with try/catch inside
function testEvalTryCatch() {
  eval("try {\n  throw \"error msg\"\n} catch e {\n  caught = e\n}")
  eval("assert(caught == \"error msg\")")
}

# 14. Nested eval: eval inside eval
function testEvalNestedCall() {
  result = eval("eval(\"1 + 2\")")
  assert(result == 3)
}

# 15. Many repeated evals (stress test)
function testEvalStress() {
  eval("total = 0\ni = 0\nwhile i < 10 {\n  total = total + i\n  i = i + 1\n}\nassert(total == 45)")
}

# 16. exec with control flow
function testExecControlFlow() {
  exec("if true {\n  flag = 1\n} else {\n  flag = 0\n}")
  exec("assert(flag == 1)")
}

# 17. eval closure function
function testEvalClosure() {
  eval("function makeCounter(start) {\n  function count() {\n    return start\n  }\n  return count\n}")
  eval("c = makeCounter(42)")
  eval("assert(c() == 42)")
}

# 18. exec modifying existing variables
function testExecModify() {
  exec("base = 100")
  exec("base = base + 50")
  exec("assert(base == 150)")
  exec("base = base * 2")
  exec("assert(base == 300)")
}

# 19. eval with type annotation
function testEvalTypeAnnot() {
  eval("a : int = 5")
  eval("assert(a == 5)")
  eval("b : str = \"hello\"")
  eval("assert(b == \"hello\")")
}

# 20. Cross-eval function with closure
function testEvalCrossClosure() {
  eval("function genAdder(x) {\n  function adder(n) {\n    return x + n\n  }\n  return adder\n}")
  eval("add5 = genAdder(5)")
  eval("add10 = genAdder(10)")
  eval("assert(add5(3) == 8)")
  eval("assert(add10(3) == 13)")
}

# 21. eval recursion
function testEvalRecursion() {
  eval("function fact(n) {\n  if n <= 1 {\n    return 1\n  }\n  return n * fact(n - 1)\n}")
  eval("assert(fact(5) == 120)")
  eval("assert(fact(10) == 3628800)")
}

# 22. exec inside eval and vice versa
function testEvalExecNest() {
  exec("eval(\"nested_val = 999\")")
  exec("assert(nested_val == 999)")
}

# Run all tests
testEvalReturn()
<: "01 testEvalReturn done"
testEvalExpr()
<: "02 testEvalExpr done"
testExecBasic()
<: "03 testExecBasic done"
testExecMultiple()
<: "04 testExecMultiple done"
testEvalInFunc()
<: "05 testEvalInFunc done"
testEvalWhile()
<: "06 testEvalWhile done"
testEvalFor()
<: "07 testEvalFor done"
testEvalCrossArray()
<: "08 testEvalCrossArray done"
testEvalDict()
<: "09 testEvalDict done"
testEvalSet()
<: "10 testEvalSet done"
testEvalStringMethods()
<: "11 testEvalStringMethods done"
testEvalSlice()
<: "12 testEvalSlice done"
testEvalTryCatch()
<: "13 testEvalTryCatch done"
testEvalNestedCall()
<: "14 testEvalNestedCall done"
testEvalStress()
<: "15 testEvalStress done"
testExecControlFlow()
<: "16 testExecControlFlow done"
testEvalClosure()
<: "17 testEvalClosure done"
testExecModify()
<: "18 testExecModify done"
testEvalTypeAnnot()
<: "19 testEvalTypeAnnot done"
testEvalCrossClosure()
<: "20 testEvalCrossClosure done"
testEvalRecursion()
<: "21 testEvalRecursion done"
testEvalExecNest()
<: "22 testEvalExecNest done"

<: "All complex eval/exec tests passed!\n"
