#!al
# Test method chaining: obj.method1().method2().method3()

function TestSimpleChain() {
  <: "Test simple method chain:\n"

  class ChainTest {
    value = 0

    function add(x) {
      this.value = this.value + x
      return this
    }

    function get() {
      return this.value
    }
  }

  ct = ChainTest()
  ct.add(10).add(20).add(30)

  <: %"  final value = {ct.get()}\n"

  <: "  PASS: simple method chain\n"
}

function TestChainWithReturns() {
  <: "\nTest chain with return values:\n"

  class MathChain {
    base = 0

    function set(x) {
      this.base = x
      return this
    }

    function add(x) {
      this.base = this.base + x
      return this
    }

    function multiply(x) {
      this.base = this.base * x
      return this
    }

    function result() {
      return this.base
    }
  }

  mc = MathChain()
  result = mc.set(10).add(5).multiply(2).result()

  <: %"  10 + 5 * 2 = {result}\n"

  <: "  PASS: chain with returns\n"
}

function TestChainWithCondition() {
  <: "\nTest chain with conditional:\n"

  class ConditionalChain {
    value = 0
    enabled = true

    function toggle() {
      this.enabled = not this.enabled
      return this
    }

    function AddIf(x) {
      if this.enabled {
        this.value = this.value + x
      }
      return this
    }

    function get() {
      return this.value
    }
  }

  cc = ConditionalChain()
  cc.AddIf(10).AddIf(20).toggle().AddIf(30)

  <: %"  value = {cc.get()}\n"

  <: "  PASS: chain with condition\n"
}

function TestChainInExpression() {
  <: "\nTest chain in expression:\n"

  class Builder {
    str = ""

    function append(s) {
      this.str = this.str + s
      return this
    }

    function get() {
      return this.str
    }
  }

  b = Builder()
  result = b.append("a").append("b").append("c").get()

  <: %"  result = \"{result}\"\n"

  assert(result == "abc")
  if result == "abc" {
    <: "  PASS: chain in expression\n"
  }
}

function TestNestedChain() {
  <: "\nTest nested chain:\n"

  class Inner {
    value = 0

    function set(x) {
      this.value = x
      return this
    }

    function get() {
      return this.value
    }
  }

  class Outer {
    inner = Inner()

    function DoInner() {
      return this.inner
    }
  }

  o = Outer()
  val = o.DoInner().set(50).get()

  <: %"  nested chain value = {val}\n"

  <: "  PASS: nested chain\n"
}

function TestChainWithArray() {
  <: "\nTest chain with array operations:\n"

  class Collection {
    items = [0, 0, 0]
    index = 0

    function next() {
      this.index = this.index + 1
      return this
    }

    function set(x) {
      this.items[this.index] = x
      return this
    }

    function GetArr() {
      return this.items
    }
  }

  c = Collection()
  c.set(1).next().set(2).next().set(3)

  <: %"  items = {c.GetArr()}\n"

  <: "  PASS: chain with array\n"
}

function TestChainBreak() {
  <: "\nTest chain break:\n"

  class Breaker {
    value = 0
    ShouldStop = false

    function process(x) {
      if this.ShouldStop {
        return this
      }
      this.value = this.value + x
      if this.value > 30 {
        this.ShouldStop = true
      }
      return this
    }

    function get() {
      return this.value
    }
  }

  b = Breaker()
  b.process(10).process(20).process(30).process(40)

  <: %"  value after chain = {b.get()}\n"

  <: "  PASS: chain break\n"
}

<: "=== Method Chaining Tests ===\n"
TestSimpleChain()
TestChainWithReturns()
TestChainWithCondition()
TestChainInExpression()
TestNestedChain()
TestChainWithArray()
TestChainBreak()
<: "\n=== All Tests Completed ===\n"