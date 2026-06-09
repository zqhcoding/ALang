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
  <: "\nTest feedInput + input() - int:\n"

  feedInput("99")
  r = input()
  assert(type(r) == type(99))
  assert(r == 99)

  <: "  PASS: feedInput + input() int\n"
}

function TestFeedInputWithInputFloat() {
  <: "\nTest feedInput + input() - float:\n"

  feedInput("3.14")
  r = input()
  assert(type(r) == type(3.14))

  <: "  PASS: feedInput + input() float\n"
}

function TestFeedInputWithInputString() {
  <: "\nTest feedInput + input() - string:\n"

  feedInput("\"hello input\"")
  r = input()
  assert(type(r) == type(""))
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

  feedInput("10")
  feedInput("20")
  feedInput("\"thirty\"")
  a : int
  >: a
  assert(a == 10)
  t = readLine()
  assert(t == "20")
  u = input()
  assert(u == "thirty")

  <: "  PASS: mixed consumers\n"
}

function TestFeedInputEmptyString() {
  <: "\nTest empty string via feedInput:\n"

  feedInput("")
  s = readLine()
  assert(s == "")

  <: "  PASS: empty string\n"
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
TestFeedInputEmptyString()
TestFeedInputReturnsVoid()
<: "\n=== All feedInput Tests Completed ===\n"
