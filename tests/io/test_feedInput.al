#!al
# Test feedInput() intrinsic and its interaction with >:input, readLine(), input()

function TestFeedInputWithAssign() {
  <: "Test feedInput + >:input:\n"

  feedInput("42")
  x : int
  >: x
  assert(x == 42)

  <: "  PASS: feedInput + >:input\n"
}

function TestFeedInputWithReadLine() {
  <: "\nTest feedInput + readLine():\n"

  feedInput("hello world")
  s = readLine()
  assert(s == "hello world")

  <: "  PASS: feedInput + readLine()\n"
}

function TestFeedInputWithInputInt() {
  <: "\nTest feedInput + input() - str (explicit parse):\n"

  feedInput("99")
  r = input()
  assert(type(r).name == "str")
  assert(int(r) == 99)

  <: "  PASS: feedInput + input() str\n"
}

function TestFeedInputWithInputFloat() {
  <: "\nTest feedInput + input() - str (explicit parse):\n"

  feedInput("3.14")
  r = input()
  assert(type(r).name == "str")
  assert(float(r) == 3.14)

  <: "  PASS: feedInput + input() float\n"
}

function TestFeedInputWithInputString() {
  <: "\nTest feedInput + input() - string:\n"

  feedInput("hello input")
  r = input()
  assert(type(r).name == "str")
  assert(r == "hello input")

  <: "  PASS: feedInput + input() string\n"
}

function TestMultipleFeedInputOrder() {
  <: "\nTest multiple feedInput preserve order:\n"

  feedInput("first")
  feedInput("second")
  feedInput("third")
  assert(readLine() == "first")
  assert(readLine() == "second")
  assert(readLine() == "third")

  <: "  PASS: multiple feedInput order\n"
}

function TestMixedConsumers() {
  <: "\nTest mixed consumers share same queue:\n"

  feedInput("10\n")
  feedInput("20\n")
  feedInput("\"thirty\"")
  a : int
  >: a
  assert(a == 10)
  t = readLine()
  assert(t == "20")
  u = input()
  assert(u == "\"thirty\"")

  <: "  PASS: mixed consumers\n"
}

function TestFeedInputEof() {
  <: "\nTest EOF via feedInput(void):\n"

  feedInput(void)
  s = readLine()
  assert(s == void)

  <: "  PASS: EOF (void)\n"
}

function TestFeedInputReturnsVoid() {
  <: "\nTest feedInput returns void:\n"

  feedInput("consume_me")
  r = feedInput("consume_me")
  assert(r == void)
  _ = readLine()
  _ = readLine()

  <: "  PASS: feedInput returns void\n"
}

<: "=== feedInput Tests ===\n"
TestFeedInputWithAssign()
TestFeedInputWithReadLine()
TestFeedInputWithInputInt()
TestFeedInputWithInputFloat()
TestFeedInputWithInputString()
TestMultipleFeedInputOrder()
TestMixedConsumers()
TestFeedInputEof()
TestFeedInputReturnsVoid()
<: "\n=== All feedInput Tests Completed ===\n"
