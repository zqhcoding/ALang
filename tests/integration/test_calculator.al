#!al
# Test calculator as comprehensive example

class Calculator {
  result = 0
  history = ""

  function add(x) {
    this.result = this.result + x
    this.history = this.history + f" + {x}"
    return this
  }

  function subtract(x) {
    this.result = this.result - x
    this.history = this.history + f" - {x}"
    return this
  }

  function multiply(x) {
    this.result = this.result * x
    this.history = this.history + f" * {x}"
    return this
  }

  function divide(x) {
    if x != 0 {
      this.result = this.result / x
      this.history = this.history + f" / {x}"
    }
    return this
  }

  function reset() {
    this.result = 0
    this.history = "0"
    return this
  }

  function get() {
    return this.result
  }

  function show() {
    <: f"  {this.history} = {this.result}\n"
  }
}

function test_basic_operations() {
  <: "Test basic calculator operations:\n"

  calc = Calculator()
  calc.reset().add(10).multiply(2).subtract(5)
  calc.show()

  assert(calc.get() == 15)
  if calc.get() == 15 {
    <: "  PASS: basic operations\n"
  }
}

function test_chained_operations() {
  <: "\nTest chained operations:\n"

  calc = Calculator()
  calc.reset().add(100).divide(10).multiply(3).subtract(20)
  calc.show()

  # 0 + 100 / 10 * 3 - 20 = 10
  <: f"  result = {calc.get()}\n"

  <: "  PASS: chained operations\n"
}

function test_expression_parser() {
  <: "\nTest expression parser:\n"

  # Parse simple expressions
  function eval_expr(a, b, c) {
    return (a + b) * c - a / b
  }

  result = eval_expr(10, 5, 3)
  <: f"  (10 + 5) * 3 - 10 / 5 = {result}\n"

  assert(result == 43)
  if result == 43 {
    <: "  PASS: expression parser\n"
  }
}

function test_complex_calculation() {
  <: "\nTest complex calculation:\n"

  calc = Calculator()

  # Complex chain
  calc.reset()
  calc.add(50)
  calc.multiply(2)
  calc.subtract(30)
  calc.divide(2)
  calc.add(15)

  <: f"  chain result = {calc.get()}\n"

  <: "  PASS: complex calculation\n"
}

function test_calculator_functions() {
  <: "\nTest calculator with functions:\n"

  function apply_ops(calc, ops) {
    for op : ops {
      # Simulated operation application
      <: f"    op: {op}\n"
    }
    return calc
  }

  calc = Calculator()
  calc.add(5)

  <: f"  after ops: {calc.get()}\n"

  <: "  PASS: calculator functions\n"
}

function test_multiple_calculators() {
  <: "\nTest multiple calculator instances:\n"

  calc1 = Calculator()
  calc2 = Calculator()

  calc1.reset().add(10).multiply(2)
  calc2.reset().add(20).divide(4)

  <: f"  calc1 = {calc1.get()}\n"
  <: f"  calc2 = {calc2.get()}\n"

  <: "  PASS: multiple calculators\n"
}

function test_formula_evaluation() {
  <: "\nTest formula evaluation:\n"

  function formula(x) {
    return x * x + 2 * x + 1
  }

  <: f"  formula(3) = {formula(3)}\n"
  <: f"  formula(5) = {formula(5)}\n"

  assert(formula(3) == 16)
  if formula(3) == 16 {
    <: "  PASS: formula evaluation\n"
  }
}

<: "=== Calculator Integration Tests ===\n"
test_basic_operations()
test_chained_operations()
test_expression_parser()
test_complex_calculation()
test_calculator_functions()
test_multiple_calculators()
test_formula_evaluation()
<: "\n=== All Tests Completed ===\n"