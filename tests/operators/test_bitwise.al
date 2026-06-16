#!al
# Test bitwise operators: &, |, ^, <<, >>, ~

function TestBitwiseAnd() {
  <: "Test bitwise AND (&):\n"

  band1 = 5 & 3
  <: %"  5 & 3 = {band1}\n"

  band2 = 12 & 10
  <: %"  12 & 10 = {band2}\n"

  band3 = 255 & 15
  <: %"  255 & 15 = {band3}\n"

  assert(band1 == 1)
  assert(band2 == 8)
  assert(band3 == 15)
  <: "  PASS: & works\n"
}

function TestBitwiseOr() {
  <: "\nTest bitwise OR (|):\n"

  bor1 = 5 | 3
  <: %"  5 | 3 = {bor1}\n"

  bor2 = 12 | 10
  <: %"  12 | 10 = {bor2}\n"

  bor3 = 0 | 255
  <: %"  0 | 255 = {bor3}\n"

  bor4 = 128 | 64 | 32
  <: %"  128 | 64 | 32 = {bor4}\n"

  assert(bor1 == 7)
  assert(bor2 == 14)
  assert(bor3 == 255)
  assert(bor4 == 224)
  <: "  PASS: | works\n"
}

function TestBitwiseXor() {
  <: "\nTest bitwise XOR (^):\n"

  bxor1 = 5 ^ 3
  <: %"  5 ^ 3 = {bxor1}\n"

  bxor2 = 12 ^ 10
  <: %"  12 ^ 10 = {bxor2}\n"

  bxor3 = 255 ^ 255
  <: %"  255 ^ 255 = {bxor3}\n"

  bxor4 = 240 ^ 15
  <: %"  240 ^ 15 = {bxor4}\n"

  # Hex versions
  bxor5 = 0xFF ^ 0x0F
  <: %"  0xFF ^ 0x0F = {bxor5}\n"

  assert(bxor1 == 6)
  assert(bxor2 == 6)
  assert(bxor3 == 0)
  assert(bxor4 == 255)
  assert(bxor5 == 240)
  <: "  PASS: ^ works\n"
}

function TestShiftLeft() {
  <: "\nTest left shift (<<):\n"

  shl1 = 1 << 1
  <: %"  1 << 1 = {shl1}\n"

  shl2 = 1 << 8
  <: %"  1 << 8 = {shl2}\n"

  shl3 = 3 << 2
  <: %"  3 << 2 = {shl3}\n"

  shl4 = 1024 << 1
  <: %"  1024 << 1 = {shl4}\n"

  assert(shl1 == 2)
  assert(shl2 == 256)
  assert(shl3 == 12)
  assert(shl4 == 2048)
  <: "  PASS: << works\n"
}

function TestShiftRight() {
  <: "\nTest right shift (>>):\n"

  shr1 = 16 >> 2
  <: %"  16 >> 2 = {shr1}\n"

  shr2 = 1024 >> 5
  <: %"  1024 >> 5 = {shr2}\n"

  shr3 = 7 >> 1
  <: %"  7 >> 1 = {shr3}\n"

  shr4 = 100 >> 3
  <: %"  100 >> 3 = {shr4}\n"

  assert(shr1 == 4)
  assert(shr2 == 32)
  assert(shr3 == 3)
  assert(shr4 == 12)
  <: "  PASS: >> works\n"
}

function TestBitwiseNot() {
  <: "\nTest bitwise NOT (~) on int:\n"

  bnot1 = ~0
  <: %"  ~0 = {bnot1}\n"

  bnot2 = ~1
  <: %"  ~1 = {bnot2}\n"

  bnot3 = ~(-1)
  <: %"  ~(-1) = {bnot3}\n"

  bnot4 = ~255
  <: %"  ~255 = {bnot4}\n"

  bnot5 = ~~5
  <: %"  ~~5 = {bnot5}\n"

  assert(bnot1 == -1)
  assert(bnot2 == -2)
  assert(bnot3 == 0)
  assert(bnot4 == -256)
  assert(bnot5 == 5)
  <: "  PASS: ~ on int works\n"
}

function TestTildeListReverse() {
  <: "\nTest tilde (~) on list (reverse):\n"

  arr = [1, 2, 3]
  rev = ~arr
  <: %"  ~[1,2,3] = {rev}\n"

  emptyArr = []
  revEmpty = ~emptyArr
  <: %"  ~[] = {revEmpty}\n"

  assert(rev[0] == 3 && rev[1] == 2 && rev[2] == 1)
  assert(revEmpty.len == 0)
  <: "  PASS: ~ on list reverses elements\n"
}

function TestBitwiseCombinations() {
  <: "\nTest bitwise combinations:\n"

  mix1 = (5 & 3) | (2 ^ 1)
  <: %"  (5 & 3) | (2 ^ 1) = {mix1}\n"

  mix2 = (1 << 3) & 15
  <: %"  (1 << 3) & 15 = {mix2}\n"

  mix3 = 1 | 2 | 4 | 8
  <: %"  1 | 2 | 4 | 8 = {mix3}\n"

  mix4 = 1 << 3 | 1 << 1
  <: %"  1 << 3 | 1 << 1 = {mix4}\n"

  assert(mix1 == 3)
  assert(mix2 == 8)
  assert(mix3 == 15)
  assert(mix4 == 10)
  <: "  PASS: bitwise combinations work\n"
}

<: "=== Bitwise Operator Tests ===\n"
TestBitwiseAnd()
TestBitwiseOr()
TestBitwiseXor()
TestShiftLeft()
TestShiftRight()
TestBitwiseNot()
TestTildeListReverse()
TestBitwiseCombinations()
<: "\n=== All Tests Completed ===\n"
