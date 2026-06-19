#!al
# Test: comprehensive closure and upvalue scenarios

# 1. Basic closure: return function captures outer variable
function counter() {
  i = 0
  return function _() {
    extern i
    i = i + 1
    return i
  }
}

num = counter()
assert(num() == 1)
assert(num() == 2)
assert(num() == 3)
<: "PASS: basic closure with shared mutation\n"

# 2. Multiple closures sharing same upvalue
function SharedState() {
  x = 0
  function getter() {
    return x
  }
  function setter(val) {
    extern x
    x = val
  }
  return [getter, setter]
}

funcs = SharedState()
getter = funcs[0]
setter = funcs[1]
setter(42)
assert(getter() == 42)
setter(100)
assert(getter() == 100)
<: "PASS: multiple closures sharing same upvalue\n"

# 3. Closure capturing function parameter
function MakeAdder(n) {
  return function _(x) {
    return x + n
  }
}

add5 = MakeAdder(5)
add10 = MakeAdder(10)
assert(add5(3) == 8)
assert(add10(3) == 13)
<: "PASS: closure capturing parameter\n"

# 4. Nested closure (closure inside closure)
function outer() {
  x = 10
  function middle() {
    y = 20
    return function _() {
      return x + y
    }
  }
  return middle()
}

fn = outer()
assert(fn() == 30)
<: "PASS: nested closure (3 levels)\n"

# 5. Escaping closure (returned from parent, upvalue closes)
function EscapingClosure() {
  val = 999
  return function _() {
    return val
  }
}

fn = EscapingClosure()
assert(fn() == 999)
<: "PASS: escaping closure with closed upvalue\n"

# 6. Closure modifying outer scope variable (shared mutation)
function accumulator() {
  total = 0
  function add(n) {
    extern total
    total = total + n
    return total
  }
  return add
}

acc = accumulator()
assert(acc(10) == 10)
assert(acc(20) == 30)
assert(acc(5) == 35)
<: "PASS: accumulator closure\n"

# 7. Independent closures (no sharing)
function MakePair() {
  a = 0
  b = 0
  function IncA() {
    extern a
    a = a + 1
    return a
  }
  function IncB() {
    extern b
    b = b + 1
    return b
  }
  return [IncA, IncB]
}

pair = MakePair()
ia = pair[0]
ib = pair[1]
assert(ia() == 1)
assert(ia() == 2)
assert(ib() == 1)
assert(ia() == 3)
assert(ib() == 2)
<: "PASS: independent closures capturing different variables\n"

<: "\n=== All Closure Tests Completed ===\n"