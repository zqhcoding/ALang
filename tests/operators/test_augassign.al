#!al
# Test augmented assignment operators: +=, -=, *=, /=, %=

function TestAddAssign() {
  <: "Test add assign (+=):\n"

  # Basic += with int
  x = 10
  x += 5
  <: %"  x=10, x+=5 => x = {x}\n"

  # += with float
  y = 3.14
  y += 0.86
  <: %"  y=3.14, y+=0.86 => y = {y}\n"

  # += with expression
  z = 10
  z += 5 * 2
  <: %"  z=10, z+=5*2 => z = {z}\n"

  assert(x == 15)
  if x == 15 {
    <: "  PASS: += works\n"
  }
}

function TestSubAssign() {
  <: "\nTest subtract assign (-=):\n"

  # Basic -= with int
  a = 20
  a -= 5
  <: %"  a=20, a-=5 => a = {a}\n"

  # -= with float
  b = 10.5
  b -= 2.5
  <: %"  b=10.5, b-=2.5 => b = {b}\n"

  # -= with expression
  c = 50
  c -= 10 + 5
  <: %"  c=50, c-=10+5 => c = {c}\n"

  assert(a == 15)
  if a == 15 {
    <: "  PASS: -= works\n"
  }
}

function TestMulAssign() {
  <: "\nTest multiply assign (*=):\n"

  # Basic *= with int
  m = 5
  m *= 4
  <: %"  m=5, m*=4 => m = {m}\n"

  # *= with float
  n = 2.5
  n *= 2.0
  <: %"  n=2.5, n*=2.0 => n = {n}\n"

  # *= with expression
  o = 10
  o *= 3 - 1
  <: %"  o=10, o*=3-1 => o = {o}\n"

  assert(m == 20)
  if m == 20 {
    <: "  PASS: *= works\n"
  }
}

function TestDivAssign() {
  <: "\nTest divide assign (/=):\n"

  # Basic /= with int
  d = 20
  d /= 4
  <: %"  d=20, d/=4 => d = {d}\n"

  # /= with float
  e = 15.0
  e /= 3.0
  <: %"  e=15.0, e/=3.0 => e = {e}\n"

  # /= with expression
  f = 100
  f /= 5 * 2
  <: %"  f=100, f/=5*2 => f = {f}\n"

  assert(d == 5)
  if d == 5 {
    <: "  PASS: /= works\n"
  }
}

function TestModAssign() {
  <: "\nTest modulo assign (%=):\n"

  # Basic %= with int
  r = 17
  r %= 5
  <: %"  r=17, r%=5 => r = {r}\n"

  # %= with larger divisor
  s = 10
  s %= 20
  <: %"  s=10, s%=20 => s = {s}\n"

  # %= with expression
  t = 25
  t %= 7 + 3
  <: %"  t=25, t%=7+3 => t = {t}\n"

  assert(r == 2)
  if r == 2 {
    <: "  PASS: %= works\n"
  } else {
    <: "  NOTE: %= may not be fully implemented\n"
  }
}

function TestBitwiseAndAssign() {
  <: "\nTest bitwise AND assign (&=):\n"

  x = 5
  x &= 3
  <: %"  x=5, x&=3 => x = {x}\n"

  y = 12
  y &= 10
  <: %"  y=12, y&=10 => y = {y}\n"

  assert(x == 1)
  assert(y == 8)
  if x == 1 && y == 8 {
    <: "  PASS: &= works\n"
  }
}

function TestBitwiseOrAssign() {
  <: "\nTest bitwise OR assign (|=):\n"

  x = 5
  x |= 3
  <: %"  x=5, x|=3 => x = {x}\n"

  y = 12
  y |= 10
  <: %"  y=12, y|=10 => y = {y}\n"

  assert(x == 7)
  assert(y == 14)
  if x == 7 && y == 14 {
    <: "  PASS: |= works\n"
  }
}

function TestBitwiseXorAssign() {
  <: "\nTest bitwise XOR assign (^=):\n"

  x = 5
  x ^= 3
  <: %"  x=5, x^=3 => x = {x}\n"

  y = 255
  y ^= 255
  <: %"  y=255, y^=255 => y = {y}\n"

  assert(x == 6)
  assert(y == 0)
  if x == 6 && y == 0 {
    <: "  PASS: ^= works\n"
  }
}

function TestShiftLeftAssign() {
  <: "\nTest left shift assign (<<=):\n"

  x = 1
  x <<= 4
  <: %"  x=1, x<<=4 => x = {x}\n"

  y = 3
  y <<= 2
  <: %"  y=3, y<<=2 => y = {y}\n"

  assert(x == 16)
  assert(y == 12)
  if x == 16 && y == 12 {
    <: "  PASS: <<= works\n"
  }
}

function TestShiftRightAssign() {
  <: "\nTest right shift assign (>>=):\n"

  x = 256
  x >>= 3
  <: %"  x=256, x>>=3 => x = {x}\n"

  y = 100
  y >>= 3
  <: %"  y=100, y>>=3 => y = {y}\n"

  assert(x == 32)
  assert(y == 12)
  if x == 32 && y == 12 {
    <: "  PASS: >>= works\n"
  }
}

function TestChainedAugassign() {
  <: "\nTest chained augmented assignment:\n"

  val = 100
  <: %"  initial val = {val}\n"

  val += 10
  <: %"  val += 10 => {val}\n"

  val -= 5
  <: %"  val -= 5 => {val}\n"

  val *= 2
  <: %"  val *= 2 => {val}\n"

  val /= 10
  <: %"  val /= 10 => {val}\n"

  # Expected: 100+10-5=105, *2=210, /10=21
  assert(val == 21)
  if val == 21 {
    <: "  PASS: chained augmented assignment works\n"
  }
}

function TestAugassignInLoop() {
  <: "\nTest augmented assignment in loop:\n"

  sum = 0
  i = 1
  while i <= 5 {
    sum += i
    i += 1
  }
  <: %"  sum of 1..5 = {sum}\n"

  product = 1
  j = 1
  while j <= 4 {
    product *= j
    j += 1
  }
  <: %"  product of 1..4 = {product}\n"

  assert(sum == 15 && product == 24)
  if sum == 15 && product == 24 {
    <: "  PASS: augmented assignment in loop works\n"
  }
}

<: "=== Augmented Assignment Tests ===\n"
TestAddAssign()
TestSubAssign()
TestMulAssign()
TestDivAssign()
TestModAssign()
TestBitwiseAndAssign()
TestBitwiseOrAssign()
TestBitwiseXorAssign()
TestShiftLeftAssign()
TestShiftRightAssign()
TestChainedAugassign()
TestAugassignInLoop()
<: "\n=== All Tests Completed ===\n"