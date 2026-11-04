#!al
# Test keyword argument support in function calls

######################################################################
# Section 1: Static (known) function calls with keyword args
# These use CallDirect + DeKwargsAndEmitArgs (compile-time reorder)
######################################################################

# Test 1: All keyword args, normal order
function foo1(a, b, c) { return a + b + c }
r1 = foo1(a=1, b=2, c=3)
assert(r1 == 6)

# Test 2: All keyword args, reversed order
r2 = foo1(c=3, a=1, b=2)
assert(r2 == 6)

# Test 3: Mixed positional + keyword
function foo2(a, b, c) { return a * b - c }
r3 = foo2(2, b=5, c=3)
assert(r3 == 7)

# Test 4: With defaults, all keyword
function foo3(a, b=10, c=100) { return a + b + c }
r4 = foo3(a=1)
assert(r4 == 111)

# Test 5: Keyword args with some defaults overridden
r5 = foo3(a=1, c=50)
assert(r5 == 61)

# Test 6: Mixed positional + keyword with defaults
r6 = foo3(5, c=20)
assert(r6 == 35)

# Test 7: Single keyword arg
function bar(a) { return a * 2 }
r7 = bar(a=21)
assert(r7 == 42)

# Test 8: All keyword args, every possible permutation
function sum3(a, b, c) { return a + b + c }
assert(sum3(a=1, b=2, c=3) == 6)
assert(sum3(a=1, c=3, b=2) == 6)
assert(sum3(b=2, a=1, c=3) == 6)
assert(sum3(b=2, c=3, a=1) == 6)
assert(sum3(c=3, a=1, b=2) == 6)
assert(sum3(c=3, b=2, a=1) == 6)

# Test 9: Positional + keyword mixed
function sub(a, b) { return a - b }
assert(sub(10, b=3) == 7)

# Test 10: Static function with nested keyword calls
function inner(a, b) { return a - b }
function outer(x) {
  return inner(a=x, b=1) + inner(b=2, a=3)
}
assert(outer(10) == 10)

# Test 11: Static keyword + default, skip positional
function withDefaults(a, b=2, c=3) { return a * b + c }
assert(withDefaults(5) == 13)          # 5*2+3=13
assert(withDefaults(5, c=10) == 20)    # 5*2+10=20
assert(withDefaults(a=5, c=10) == 20)

######################################################################
# Section 2: Dynamic (unknown) function calls with keyword args
# These use LoadGlobal + EmitKeywordArgs + DoCallKw (runtime resolve)
######################################################################

# Test 12: Dynamic call via variable
function dynAdd(a, b) { return a + b }
f = dynAdd
assert(f(a=10, b=3) == 13)
assert(f(b=3, a=10) == 13)

# Test 13: Dynamic call with defaults
function dynDefault(a, b=10) { return a + b }
g = dynDefault
assert(g(a=5) == 15)
assert(g(a=5, b=20) == 25)

# Test 14: Dynamic call, mixed positional + keyword
assert(g(5, b=20) == 25)

######################################################################
# Section 3: Method calls with keyword args
######################################################################

# Test 15: Method with keyword args (known method in methodTable)
class Calc {
  x = 0
  y = 0
}
c = Calc(x=10, y=20)

function addToCalc(obj, a, b) { return obj.x + a + obj.y + b }
assert(addToCalc(c, a=5, b=3) == 38)
assert(addToCalc(c, b=3, a=5) == 38)

# Test 16: Class method with keyword args
class Greeter {
  greeting = "Hello"
  function greet(name, punct="!") {
    return this.greeting + ", " + name + punct
  }
}
g = Greeter(greeting="Hi")
assert(g.greet(name="Alice") == "Hi, Alice!")
assert(g.greet(name="Bob", punct=".") == "Hi, Bob.")
assert(g.greet(name="Bob", punct=".") == "Hi, Bob.")
assert(g.greet("Charlie", punct="?") == "Hi, Charlie?")
assert(g.greet(punct="...", name="Dave") == "Hi, Dave...")

######################################################################
# Section 4: Edge cases
######################################################################

# Test 17: All defaults, no args
function allDefaults(x=1, y=2) { return x + y }
assert(allDefaults() == 3)
assert(allDefaults(x=10) == 12)
assert(allDefaults(y=20) == 21)
assert(allDefaults(x=10, y=20) == 30)

# Test 18: Single param
function oneParam(x) { return x * 10 }
assert(oneParam(x=5) == 50)

# Test 19: Many params
function manyParams(a, b, c, d, e, f) { return a + b + c + d + e + f }
assert(manyParams(1, 2, 3, 4, 5, 6) == 21)
assert(manyParams(a=1, b=2, c=3, d=4, e=5, f=6) == 21)
assert(manyParams(f=6, e=5, d=4, c=3, b=2, a=1) == 21)
assert(manyParams(1, 2, d=4, e=5, f=6, c=3) == 21)

# Test 20: Callable expression with keywords: (f)(a=1, b=2)
function callableExpr(a, b) { return a * b }
assert((callableExpr)(a=5, b=3) == 15)
assert((callableExpr)(b=3, a=5) == 15)

# Test 21: Dynamic callable with keywords
g2 = callableExpr
assert((g2)(a=6, b=7) == 42)
assert((g2)(b=7, a=6) == 42)

# Test 22: Nested dynamic calls
function identity(a) { return a }
h = identity
assert(h(a=10) + h(a=20) == 30)

# Test 23: Defaults with all keyword and mix
function manyDefaults(a=1, b=2, c=3, d=4) { return a + b + c + d }
assert(manyDefaults() == 10)
assert(manyDefaults(a=10) == 19)
assert(manyDefaults(c=30) == 37)
assert(manyDefaults(b=20, d=40) == 64)
assert(manyDefaults(100, c=300) == 406)
assert(manyDefaults(100, 200, d=400) == 703)

# Test 24: Param names with underscore
function under_score(a_val, b_val) { return a_val + b_val }
assert(under_score(a_val=10, b_val=20) == 30)
assert(under_score(b_val=20, a_val=10) == 30)

# Test 25: Local function (inside another function) with keywords
function TestLocalKw() {
  function localAdd(a, b) { return a + b }
  return localAdd(a=3, b=4)
}
assert(TestLocalKw() == 7)

# Test 26: Local function, reversed keywords
function TestLocalKwReversed() {
  function localSub(a, b) { return a - b }
  return localSub(b=1, a=10)
}
assert(TestLocalKwReversed() == 9)

# Test 27: Function passed as argument + keyword inside
function caller(fn, a, b) { return fn(a=a, b=b) }
function add2(a, b) { return a + b }
assert(caller(add2, a=10, b=20) == 30)

######################################################################
# Section 5: Module function calls with keyword args
# These use Inst_CallMethodKw + attr-fallback in VM (obj->attrs path)
######################################################################

# Test 28: Module function call with kwargs (e.g. logging.basicConfig)
import logging
logging.basicConfig(level=logging.DEBUG, fmt="%(message)s", stream="stderr")
assert(logging.getLogger("").level == logging.DEBUG)

# Test 29: Module function re-configured, skipping middle defaults by name
logging.basicConfig(level=logging.INFO, fmt="%(levelname)s: %(message)s")
assert(logging.getLogger("").level == logging.INFO)

<: "All keyword arg tests passed" <: "\n"
