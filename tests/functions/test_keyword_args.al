#!al
# Test keyword argument support in function calls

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

# Test 8: Dynamic call (via variable) with keywords
function add(a, b) { return a + b }
f = add
r8 = f(a=10, b=3)
assert(r8 == 13)

# Test 9: Dynamic call reversed order
r9 = f(b=3, a=10)
assert(r9 == 13)

# Test 10: Nested function call with keywords
function inner(a, b) { return a - b }
function outer(x) { return inner(a=x, b=1) + inner(b=2, a=3) }
r10 = outer(10)
assert(r10 == 10)  # (10-1)+(3-2)=9+1=10 ... wait

# Actually: inner(a=10, b=1) = 9, inner(b=2, a=3) = 1, sum = 10

# Test 11: Method with keyword args
class Calc {
  x = 0
  y = 0
}
c = Calc(x=10, y=20)
function add_to_calc(obj, a, b) { return obj.x + a + obj.y + b }
r11 = add_to_calc(c, a=5, b=3)
assert(r11 == 38)

# Test 12: Function returning keywords
function identity(a=1, b=2) { return a + b }
r12 = identity(a=5, b=6)
assert(r12 == 11)

# Test 13: Only defaults, all positional (no keywords)
r13 = identity()
assert(r13 == 3)

<: "All keyword arg tests passed" <: "\n"
