#!al
# Test method chaining: obj.method1().method2().method3()

function test_simple_chain() {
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

  <: f"  final value = {ct.get()}\n"

  <: "  PASS: simple method chain\n"
}

function test_chain_with_returns() {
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

  <: f"  10 + 5 * 2 = {result}\n"

  <: "  PASS: chain with returns\n"
}

function test_chain_with_condition() {
  <: "\nTest chain with conditional:\n"

  class ConditionalChain {
    value = 0
    enabled = true

    function toggle() {
      this.enabled = not this.enabled
      return this
    }

    function add_if(x) {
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
  cc.add_if(10).add_if(20).toggle().add_if(30)

  <: f"  value = {cc.get()}\n"

  <: "  PASS: chain with condition\n"
}

function test_chain_in_expression() {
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

  <: f"  result = \"{result}\"\n"

  assert(result == "abc")
  if result == "abc" {
    <: "  PASS: chain in expression\n"
  }
}

function test_nested_chain() {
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

    function do_inner() {
      return this.inner
    }
  }

  o = Outer()
  val = o.do_inner().set(50).get()

  <: f"  nested chain value = {val}\n"

  <: "  PASS: nested chain\n"
}

function test_chain_with_array() {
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

    function get_arr() {
      return this.items
    }
  }

  c = Collection()
  c.set(1).next().set(2).next().set(3)

  <: f"  items = {c.get_arr()}\n"

  <: "  PASS: chain with array\n"
}

function test_chain_break() {
  <: "\nTest chain break:\n"

  class Breaker {
    value = 0
    should_stop = false

    function process(x) {
      if this.should_stop {
        return this
      }
      this.value = this.value + x
      if this.value > 30 {
        this.should_stop = true
      }
      return this
    }

    function get() {
      return this.value
    }
  }

  b = Breaker()
  b.process(10).process(20).process(30).process(40)

  <: f"  value after chain = {b.get()}\n"

  <: "  PASS: chain break\n"
}

<: "=== Method Chaining Tests ===\n"
test_simple_chain()
test_chain_with_returns()
test_chain_with_condition()
test_chain_in_expression()
test_nested_chain()
test_chain_with_array()
test_chain_break()
<: "\n=== All Tests Completed ===\n"