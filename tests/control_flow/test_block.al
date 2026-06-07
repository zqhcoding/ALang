#!al
# Test standalone code blocks {}

function TestBasicBlock() {
  <: "Test basic standalone block:\n"

  # Simple block
  {
    x = 10
    <: %"  inside block: x={x}\n"
  }
  <: "  PASS: basic block executed\n"
}

function TestBlockVariableScope() {
  <: "\nTest block variable scope:\n"

  # Variable inside block
  outerVar = 100
  <: %"  before block: outer_var={outerVar}\n"

  {
    innerVar = 200
    <: %"  inside block: inner_var={innerVar}\n"
    <: %"  inside block: outer_var={outerVar}\n"

    # Can modify outer
    outerVar = outerVar + 50
  }

  <: %"  after block: outer_var={outerVar}\n"

  assert(outerVar == 150)
  if outerVar == 150 {
    <: "  PASS: block can modify outer variable\n"
  }
}

function TestNestedBlocks() {
  <: "\nTest nested blocks:\n"

  {
    level1 = "L1"
    <: %"  level1: {level1}\n"

    {
      level2 = "L2"
      <: %"    level2: {level2}\n"
      <: %"    can see level1: {level1}\n"

      {
        level3 = "L3"
        <: %"      level3: {level3}\n"
        <: %"      can see level2: {level2}\n"
        <: %"      can see level1: {level1}\n"
      }
    }
  }

  <: "  PASS: nested blocks work\n"
}

function TestBlockWithControlFlow() {
  <: "\nTest block with control flow:\n"

  # Block with if inside
  {
    x = 5
    if x > 3 {
      <: "  block + if: x > 3\n"
    }
  }

  # Block with loop inside
  {
    sum = 0
    i = 1
    while i <= 5 {
      sum = sum + i
      i = i + 1
    }
    <: %"  block + while: sum={sum}\n"

    assert(sum == 15)
    if sum == 15 {
      <: "  PASS: block with control flow\n"
    }
  }
}

function TestBlockAfterCondition() {
  <: "\nTest block after condition:\n"

  # Block after if
  val = 10
  if val > 5 {
    <: "  condition true\n"
  }

  {
    <: "  block after condition\n"
    blockVal = val * 2
    <: %"  block_val={blockVal}\n"
  }

  assert(val == 10)
  if val == 10 {
    <: "  PASS: block after condition\n"
  }
}

function TestBlockSequence() {
  <: "\nTest sequence of blocks:\n"

  total = 0

  {
    <: "  block 1\n"
    total = total + 10
  }

  {
    <: "  block 2\n"
    total = total + 20
  }

  {
    <: "  block 3\n"
    total = total + 30
  }

  <: %"  total={total}\n"

  assert(total == 60)
  if total == 60 {
    <: "  PASS: sequence of blocks\n"
  }
}

function TestBlockInFunction() {
  <: "\nTest block inside function:\n"

  function FuncWithBlock() {
    outer = "func"

    {
      inner = "block"
      <: %"    inside block: {inner}\n"
      <: %"    can access outer: {outer}\n"
    }

    <: %"  outside block: {outer}\n"
    return outer
  }

  result = FuncWithBlock()
  <: %"  function returned: {result}\n"

  <: "  PASS: block in function\n"
}

<: "=== Standalone Block Tests ===\n"
TestBasicBlock()
TestBlockVariableScope()
TestNestedBlocks()
TestBlockWithControlFlow()
TestBlockAfterCondition()
TestBlockSequence()
TestBlockInFunction()
<: "\n=== All Tests Completed ===\n"