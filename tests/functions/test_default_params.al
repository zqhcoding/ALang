#!al
# Comprehensive test for default parameter values

######################################################################
# Section 1: Basic default types (literal only)
######################################################################

# Test 1: int default
function TestIntDefault(a=5) { return a }
assert(TestIntDefault() == 5)
assert(TestIntDefault(10) == 10)
assert(TestIntDefault(0) == 0)
assert(TestIntDefault(-1) == -1)

# Test 2: float default
function TestFloatDefault(a=3.14) { return a }
assert(TestFloatDefault() == 3.14)
assert(TestFloatDefault(2.0) == 2.0)

# Test 3: bool default
function TestBoolDefault(a=true) { return a }
assert(TestBoolDefault() == true)
assert(TestBoolDefault(false) == false)
function TestBoolDefaultFalse(a=false) { return a }
assert(TestBoolDefaultFalse() == false)
assert(TestBoolDefaultFalse(true) == true)

# Test 4: str default
function TestStrDefault(a="hello") { return a }
assert(TestStrDefault() == "hello")
assert(TestStrDefault("world") == "world")
assert(TestStrDefault("") == "")

######################################################################
# Section 2: Multiple defaults, required+default mixed
######################################################################

# Test 5: Multiple defaults, various call patterns
function MultiDefaults(a=1, b=2, c=3, d=4) { return a + b + c + d }
assert(MultiDefaults() == 10)
assert(MultiDefaults(10) == 19)
assert(MultiDefaults(10, 20) == 37)
assert(MultiDefaults(10, 20, 30) == 64)
assert(MultiDefaults(10, 20, 30, 40) == 100)

# Test 6: Required + defaults (required params must come first)
function RequiredDefault(a, b=10, c=20) { return a + b + c }
assert(RequiredDefault(1) == 31)
assert(RequiredDefault(1, 2) == 23)
assert(RequiredDefault(1, 2, 3) == 6)
assert(RequiredDefault(100) == 130)
assert(RequiredDefault(100, 0) == 120)

# Test 7: Single required + single default
function HalfDefault(a, b=0) { return a + b }
assert(HalfDefault(5) == 5)
assert(HalfDefault(5, 3) == 8)

######################################################################
# Section 3: Defaults with keyword args
######################################################################

# Test 8: Keyword args skipping middle defaults
function SkipDefaults(a=1, b=2, c=3, d=4) { return a + b + c + d }
assert(SkipDefaults(c=30) == 37)       # skips a, b — uses defaults a=1, b=2
assert(SkipDefaults(b=20, d=40) == 64) # skips a, c — uses defaults a=1, c=3
assert(SkipDefaults(a=10, d=40) == 55) # skips b, c — uses defaults b=2, c=3

# Test 9: Required + keyword skipping defaults
function ReqSkipDefaults(a, b=10, c=20) { return a + b + c }
assert(ReqSkipDefaults(1) == 31)
assert(ReqSkipDefaults(1, c=30) == 41)   # uses b=10 default
assert(ReqSkipDefaults(a=5) == 35)
assert(ReqSkipDefaults(a=5, c=100) == 115)

######################################################################
# Section 4: Method defaults
######################################################################

# Test 10: Method with default
class Calc {
  function mul(a, b=2) { return a * b }
}
c = Calc()
assert(c.mul(5) == 10)
assert(c.mul(5, 3) == 15)
assert(c.mul(0) == 0)

# Test 11: Method with multiple defaults
class Counter {
  count = 0
  function Inc(step=1) {
    this.count = this.count + step
    return this.count
  }
}
ct = Counter()
assert(ct.Inc() == 1)
assert(ct.Inc() == 2)
assert(ct.Inc(5) == 7)
assert(ct.Inc(0) == 7)

# Test 12: Method defaults + keyword args
class Greeter {
  greeting = "Hello"
  function greet(name="World", punct="!") {
    return this.greeting + ", " + name + punct
  }
}
g = Greeter(greeting="Hi")
assert(g.greet() == "Hi, World!")
assert(g.greet("Alice") == "Hi, Alice!")
assert(g.greet(name="Bob") == "Hi, Bob!")
assert(g.greet(name="Bob", punct=".") == "Hi, Bob.")
assert(g.greet(punct="?", name="Charlie") == "Hi, Charlie?")

######################################################################
# Section 5: Dynamic function defaults
######################################################################

# Test 13: Dynamic call with defaults
function DynAdd(a, b=10) { return a + b }
f = DynAdd
assert(f(a=5) == 15)
assert(f(5, 20) == 25)
assert(f(1) == 11)

# Test 14: Dynamic call with required + default
function DynReqDef(a, b=100) { return a + b }
g = DynReqDef
assert(g(a=1) == 101)
assert(g(1, 200) == 201)

######################################################################
# Section 6: Edge cases
######################################################################

# Test 15: Zero defaults
function ZeroDefaults(a=0, b=0.0) { return a + b }
assert(ZeroDefaults() == 0.0)
assert(ZeroDefaults(3, 4.5) == 7.5)

# Test 16: Empty string default
function EmptyStrDefault(a="") { return a }
assert(EmptyStrDefault() == "")
assert(EmptyStrDefault("x") == "x")

# Test 17: Defaults on nested function
function TestNestedDefaults() {
  function inner(a=10) { return a + 1 }
  return inner()
}
assert(TestNestedDefaults() == 11)

# Test 18: Nested function defaults + keywords
function TestNestedDefaultsKw() {
  function inner(a=1, b=2) { return a * b }
  return inner(b=5)
}
assert(TestNestedDefaultsKw() == 5)

<: "All default param tests passed\n" <: "\n"
