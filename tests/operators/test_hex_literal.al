#!al
# Test hex literal support (0x prefix)

function TestHexBasic() {
  <: "Test hex basic:\n"

  val1 = 0xFF
  <: %"  0xFF = {val1}\n"

  val2 = 0x0A
  <: %"  0x0A = {val2}\n"

  val3 = 0x10
  <: %"  0x10 = {val3}\n"

  val4 = 0x0
  <: %"  0x0 = {val4}\n"

  val5 = 0x7FFF
  <: %"  0x7FFF = {val5}\n"

  assert(val1 == 255)
  assert(val2 == 10)
  assert(val3 == 16)
  assert(val4 == 0)
  assert(val5 == 32767)
  <: "  PASS: hex basic\n"
}

function TestHexUpperCaseX() {
  <: "\nTest hex uppercase X:\n"

  val1 = 0XFF
  <: %"  0XFF = {val1}\n"

  val2 = 0X1A
  <: %"  0X1A = {val2}\n"

  assert(val1 == 255)
  assert(val2 == 26)
  <: "  PASS: hex uppercase X\n"
}

function TestHexLowerCaseDigits() {
  <: "\nTest hex lowercase letters:\n"

  val1 = 0xff
  <: %"  0xff = {val1}\n"

  val2 = 0xdeadbeef
  <: %"  0xdeadbeef = {val2}\n"

  val3 = 0xabcdef
  <: %"  0xabcdef = {val3}\n"

  assert(val1 == 255)
  assert(val2 == 3735928559)
  assert(val3 == 11259375)
  <: "  PASS: hex lowercase\n"
}

function TestHexInBitwise() {
  <: "\nTest hex in bitwise operations:\n"

  band = 0xFF & 0x0F
  <: %"  0xFF & 0x0F = {band}\n"

  bor = 0xF0 | 0x0F
  <: %"  0xF0 | 0x0F = {bor}\n"

  bxor = 0xFF ^ 0x0F
  <: %"  0xFF ^ 0x0F = {bxor}\n"

  bnot = ~0xFF
  <: %"  ~0xFF = {bnot}\n"

  shl = 0x01 << 4
  <: %"  0x01 << 4 = {shl}\n"

  shr = 0xFF >> 4
  <: %"  0xFF >> 4 = {shr}\n"

  assert(band == 15)
  assert(bor == 255)
  assert(bxor == 240)
  assert(bnot == -256)
  assert(shl == 16)
  assert(shr == 15)
  <: "  PASS: hex in bitwise\n"
}

function TestHexMixedDecimal() {
  <: "\nTest hex mixed with decimal:\n"

  mix1 = 0xFF + 1
  <: %"  0xFF + 1 = {mix1}\n"

  mix2 = 0x100 - 1
  <: %"  0x100 - 1 = {mix2}\n"

  mix3 = 0x0A * 10
  <: %"  0x0A * 10 = {mix3}\n"

  mix4 = 0xFF / 17
  <: %"  0xFF / 17 = {mix4}\n"

  assert(mix1 == 256)
  assert(mix2 == 255)
  assert(mix3 == 100)
  assert(mix4 == 15)
  <: "  PASS: hex mixed with decimal\n"
}

<: "=== Hex Literal Tests ===\n"
TestHexBasic()
TestHexUpperCaseX()
TestHexLowerCaseDigits()
TestHexInBitwise()
TestHexMixedDecimal()
<: "\n=== All Tests Completed ===\n"
