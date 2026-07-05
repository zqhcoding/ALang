#!al
# Test eval/exec complex scenarios

# 1. eval return value
function TestEvalReturn() {
  result = eval("42")
  assert(result == 42)
  result = eval("3.14")
  assert(result == 3.14)
  result = eval("true")
  assert(result == true)
}

# 2. eval expression result
function TestEvalExpr() {
  result = eval("2 + 3 * 4")
  assert(result == 14)
  result = eval("10 / 3 > 2")
  assert(result == true)
}

# 3. exec basic
function TestExecBasic() {
  exec("x = 42")
  assert(x == 42)
  exec("x = x + 1")
  assert(x == 43)
}

# 4. exec with multiple statements
function TestExecMultiple() {
  exec("a = 10\nb = 20\nc = a + b")
  assert(a == 10)
  assert(b == 20)
  assert(c == 30)
}

# 5. eval inside a function
function DoEval(code) {
  return eval(code)
}

function TestEvalInFunc() {
  result = DoEval("99")
  assert(result == 99)
  DoEval("z = 100")
  assert(z == 100)
}

# 6. eval with while loop
function TestEvalWhile() {
  eval("i = 0\ns = 0\nwhile i < 5 {\n  s = s + i\n  i = i + 1\n}\nassert(s == 10)")
}

# 7. eval with for loop
function TestEvalFor() {
  eval("arr = [1, 2, 3, 4, 5]\nsum = 0\nfor elem : arr {\n  sum = sum + elem\n}\nassert(sum == 15)")
}

# 8. Cross-eval with arrays
function TestEvalCrossArray() {
  eval("arr = [10, 20, 30]")
  eval("assert(arr[0] == 10)")
  eval("assert(arr[1] == 20)")
  eval("assert(arr[2] == 30)")
  eval("arr[1] = 99")
  eval("assert(arr[1] == 99)")
}

# 9. eval with dict
function TestEvalDict() {
  eval("d = {\"a\": 1, \"b\": 2}")
  eval("assert(d[\"a\"] == 1)")
  eval("assert(d[\"b\"] == 2)")
  eval("d[\"c\"] = 3")
  eval("assert(d[\"c\"] == 3)")
  eval("assert(d.len == 3)")
}

# 10. eval with set
function TestEvalSet() {
  eval("s = {1, 2, 3}")
  eval("assert(s.contains(1))")
  eval("assert(not s.contains(4))")
}

# 11. eval with string methods
function TestEvalStringMethods() {
  eval("s = \"Hello World\"")
  eval("assert(s.upper() == \"HELLO WORLD\")")
  eval("assert(s.lower() == \"hello world\")")
  eval("assert(s.len == 11)")
}

# 12. eval with slice
function TestEvalSlice() {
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
function TestEvalTryCatch() {
  eval("try {\n  throw \"error msg\"\n} catch e {\n  caught = e\n}")
  eval("assert(caught == \"error msg\")")
}

# 14. Nested eval: eval inside eval
function TestEvalNestedCall() {
  result = eval("eval(\"1 + 2\")")
  assert(result == 3)
}

# 15. Many repeated evals (stress test)
function TestEvalStress() {
  eval("total = 0\ni = 0\nwhile i < 10 {\n  total = total + i\n  i = i + 1\n}\nassert(total == 45)")
}

# 16. exec with control flow
function TestExecControlFlow() {
  exec("if true {\n  flag = 1\n} else {\n  flag = 0\n}")
  exec("assert(flag == 1)")
}

# 17. eval closure function
function TestEvalClosure() {
  eval("function makeCounter(start) {\n  function count() {\n    return start\n  }\n  return count\n}")
  eval("c = makeCounter(42)")
  eval("assert(c() == 42)")
}

# 18. exec modifying existing variables
function TestExecModify() {
  exec("base = 100")
  exec("base = base + 50")
  exec("assert(base == 150)")
  exec("base = base * 2")
  exec("assert(base == 300)")
}

# 19. eval with type annotation
function TestEvalTypeAnnot() {
  eval("a : int = 5")
  eval("assert(a == 5)")
  eval("b : str = \"hello\"")
  eval("assert(b == \"hello\")")
}

# 20. Cross-eval function with closure
function TestEvalCrossClosure() {
  eval("function genAdder(x) {\n  function adder(n) {\n    return x + n\n  }\n  return adder\n}")
  eval("add5 = genAdder(5)")
  eval("add10 = genAdder(10)")
  eval("assert(add5(3) == 8)")
  eval("assert(add10(3) == 13)")
}

# 21. eval recursion
function TestEvalRecursion() {
  eval("function fact(n) {\n  if n <= 1 {\n    return 1\n  }\n  return n * fact(n - 1)\n}")
  eval("assert(fact(5) == 120)")
  eval("assert(fact(10) == 3628800)")
}

# 22. exec inside eval and vice versa
function TestEvalExecNest() {
  exec("eval(\"nested_val = 999\")")
  exec("assert(nested_val == 999)")
}

# 23. eval(str, globals) — custom global dict for eval
function TestEvalCustomGlobals() {
  g = {"x": 10, "y": 20}
  result = eval("x + y", g)
  assert(result == 30)

  # globals dict should NOT be modified by eval (no StoreName)
  assert(g["x"] == 10)
  assert(g["y"] == 20)
}

# 24. exec(str, globals) — custom global dict for exec
function TestExecCustomGlobals() {
  g = {"base": 100}
  exec("result = base * 2", g)
  assert(g["result"] == 200)
  assert(g["base"] == 100)
}

# 25. exec(str, globals, locals) — separate global/local dicts
function TestExecCustomGlobalsLocals() {
  g = {"factor": 10}
  l = {"x": 5}
  exec("y = x * factor", g, l)
  assert(l["y"] == 50)
  assert(l["x"] == 5)
  assert(g["factor"] == 10)

  # locals gets the new variable, globals stays unchanged (used only for lookup)
  exec("z = factor + 1", g, l)
  assert(l["z"] == 11)
}

# 26. eval(str, globals, locals) — eval with separate global/local
function TestEvalCustomGlobalsLocals() {
  g = {"pi": 3.14}
  l = {"r": 10}
  area = eval("pi * r * r", g, l)
  # result is returned, globals/locals not modified
  assert(area == 314.0)
  assert(g["pi"] == 3.14)
  assert(l["r"] == 10)
}

# 27. Multiple exec calls sharing same globals dict
function TestExecMultipleCustom() {
  ns = {}
  exec("a = 1", ns)
  exec("b = 2", ns)
  exec("c = a + b", ns)
  assert(ns["a"] == 1)
  assert(ns["b"] == 2)
  assert(ns["c"] == 3)
}

# 28. exec with custom globals dict: cross-referencing prior results
function TestExecCrossCustom() {
  ns = {"start": 5}
  exec("total = start", ns)
  exec("total = total + 10", ns)
  exec("total = total * 2", ns)
  assert(ns["total"] == 30)
  assert(ns["start"] == 5)
}

# 29. exec in custom globals with arrays
function TestExecCustomArray() {
  ns = {}
  exec("arr = [1, 2, 3]", ns)
  exec("arr[0] = 99", ns)
  exec("s = arr[0] + arr[1] + arr[2]", ns)
  assert(ns["arr"][0] == 99)
  assert(ns["arr"][1] == 2)
  assert(ns["arr"][2] == 3)
  assert(ns["s"] == 104)
}

# 30. exec in custom globals with control flow
function TestExecCustomControlFlow() {
  ns = {"n": 5}
  exec("if n > 0 {\n  sign = \"positive\"\n} else {\n  sign = \"non-positive\"\n}", ns)
  assert(ns["sign"] == "positive")
  exec("if n < 10 {\n  t = \"lt\"\n} else {\n  t = \"gte\"\n}", ns)
  assert(ns["t"] == "lt")
}

# 31. exec in custom dict with while loop
function TestExecCustomWhile() {
  ns = {"limit": 3}
  exec("i = 0\nwhile i < limit {\n  i = i + 1\n}\nassert(i == 3)", ns)
}

# 32. Custom namespace isolation: different dicts don't leak
function TestExecCustomIsolation() {
  ns1 = {}
  ns2 = {}
  exec("v = 10", ns1)
  exec("v = 20", ns2)
  assert(ns1["v"] == 10)
  assert(ns2["v"] == 20)
  assert(ns1.len == 1)
  assert(ns2.len == 1)
}

# 33. eval/exec with empty globals dict (no pre-defined names)
function TestExecEmptyCustom() {
  ns = {}
  exec("x = 1 + 2", ns)
  assert(ns["x"] == 3)
}

# 34. Mixed: default exec + custom exec
function TestExecMixedDefaultCustom() {
  # Default exec modifies module scope
  exec("module_val = 77")
  assert(module_val == 77)

  # Custom exec modifies its own dict
  ns = {}
  exec("module_val = 88", ns)
  assert(ns["module_val"] == 88)
  # Module scope should still be 77, unchanged by custom exec
  assert(module_val == 77)
}

# Run all tests
TestEvalReturn()
<: "01 testEvalReturn done"
TestEvalExpr()
<: "02 testEvalExpr done"
TestExecBasic()
<: "03 testExecBasic done"
TestExecMultiple()
<: "04 testExecMultiple done"
TestEvalInFunc()
<: "05 testEvalInFunc done"
TestEvalWhile()
<: "06 testEvalWhile done"
TestEvalFor()
<: "07 testEvalFor done"
TestEvalCrossArray()
<: "08 testEvalCrossArray done"
TestEvalDict()
<: "09 testEvalDict done"
TestEvalSet()
<: "10 testEvalSet done"
TestEvalStringMethods()
<: "11 testEvalStringMethods done"
TestEvalSlice()
<: "12 testEvalSlice done"
TestEvalTryCatch()
<: "13 testEvalTryCatch done"
TestEvalNestedCall()
<: "14 testEvalNestedCall done"
TestEvalStress()
<: "15 testEvalStress done"
TestExecControlFlow()
<: "16 testExecControlFlow done"
TestEvalClosure()
<: "17 testEvalClosure done"
TestExecModify()
<: "18 testExecModify done"
TestEvalTypeAnnot()
<: "19 testEvalTypeAnnot done"
TestEvalCrossClosure()
<: "20 testEvalCrossClosure done"
TestEvalRecursion()
<: "21 testEvalRecursion done"
TestEvalExecNest()
<: "22 testEvalExecNest done"
TestEvalCustomGlobals()
<: "23 testEvalCustomGlobals done"
TestExecCustomGlobals()
<: "24 testExecCustomGlobals done"
TestExecCustomGlobalsLocals()
<: "25 testExecCustomGlobalsLocals done"
TestEvalCustomGlobalsLocals()
<: "26 testEvalCustomGlobalsLocals done"
TestExecMultipleCustom()
<: "27 testExecMultipleCustom done"
TestExecCrossCustom()
<: "28 testExecCrossCustom done"
TestExecCustomArray()
<: "29 testExecCustomArray done"
TestExecCustomControlFlow()
<: "30 testExecCustomControlFlow done"
TestExecCustomWhile()
<: "31 testExecCustomWhile done"
TestExecCustomIsolation()
<: "32 testExecCustomIsolation done"
TestExecEmptyCustom()
<: "33 testExecEmptyCustom done"
TestExecMixedDefaultCustom()
<: "34 testExecMixedDefaultCustom done"

<: "All complex eval/exec tests passed!\n"
