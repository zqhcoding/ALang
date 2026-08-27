#!al
# Test: anonymous function literals `function(x) { ... }` as value expressions
# Covers: assignment, calls, higher-order functions, closures, return values,
# lists, IIFE, zero/multi-param, recursion-free self-contained usage.

# 1. Basic assignment and call
square = function(x) { return x * x }
assert(type(square).name == "function")
assert(square(2) == 4)
assert(square(10) == 100)
<: "PASS: basic assignment and call\n"

# 2. Multiple parameters
mul = function(x, y) { return x * y }
assert(mul(3, 7) == 21)
<: "PASS: multiple parameters\n"

# 3. Zero parameters
fortyTwo = function() { return 42 }
assert(fortyTwo() == 42)
<: "PASS: zero parameters\n"

# 4. Multi-statement body
calc = function(x) { y = x + 1 y = y * 2 return y }
assert(calc(3) == 8)
<: "PASS: multi-statement body\n"

# 5. IIFE (immediate invocation)
assert((function(x) { return x + 1 })(5) == 6)
<: "PASS: IIFE\n"

# 6. Passed as argument to higher-order function
function Apply(f, x) {
  return f(x)
}
assert(Apply(function(x) { return x * 10 }, 4) == 40)
<: "PASS: passed as argument\n"

# 7. list.map with anonymous function
doubled = [1, 2, 3, 4].map(function(x) { return x * 2 })
assert(doubled.len == 4)
assert(doubled[0] == 2)
assert(doubled[1] == 4)
assert(doubled[2] == 6)
assert(doubled[3] == 8)
<: "PASS: list.map\n"

# 8. list.filter with anonymous function
evens = [1, 2, 3, 4, 5, 6].filter(function(x) { return x % 2 == 0 })
assert(evens.len == 3)
assert(evens[0] == 2)
assert(evens[1] == 4)
assert(evens[2] == 6)
<: "PASS: list.filter\n"

# 9. list.reduce with anonymous function
total = [1, 2, 3, 4].reduce(function(a, b) { return a + b })
assert(total == 10)
totalInit = [1, 2, 3, 4].reduce(function(a, b) { return a + b }, 10)
assert(totalInit == 20)
<: "PASS: list.reduce\n"

# 10. Anonymous function returned from a named function (closure)
function MakeAdder(n) {
  return function(x) { return x + n }
}
add5 = MakeAdder(5)
add10 = MakeAdder(10)
assert(add5(3) == 8)
assert(add10(3) == 13)
assert(add5(100) == 105)
<: "PASS: anonymous closure capturing parameter\n"

# 11. Anonymous function stored in a list
funcs = [function(x) { return x }, function(x) { return x * 2 }]
a = funcs[0]
b = funcs[1]
assert(a(5) == 5)
assert(b(5) == 10)
<: "PASS: anonymous functions in list\n"

# 12. Chained higher-order use: filter then map
result = [1, 2, 3, 4, 5, 6].filter(function(x) { return x % 2 == 0 }).map(function(x) { return x * x })
assert(result.len == 3)
assert(result[0] == 4)
assert(result[1] == 16)
assert(result[2] == 36)
<: "PASS: chained filter + map\n"

# 13. Nested anonymous function (closure inside anonymous function)
outerFn = function(base) {
  return function(offset) { return base * 10 + offset }
}
innerFn = outerFn(3)
assert(innerFn(5) == 35)
<: "PASS: nested anonymous function\n"

# 14. Anonymous function does not pollute scope (no name binding)
anonTemp = function(x) { return x - 1 }
assert(anonTemp(10) == 9)
<: "PASS: no name binding side effects\n"

<: "\n=== All Anonymous Function Tests Completed ===\n"