#!al
# Test standalone code blocks {}

function test_basic_block() {
  <: "Test basic standalone block:\n"

  # Simple block
  {
    x = 10
    <: %"  inside block: x={x}\n"
  }
  <: "  PASS: basic block executed\n"
}

function test_block_variable_scope() {
  <: "\nTest block variable scope:\n"

  # Variable inside block
  outer_var = 100
  <: %"  before block: outer_var={outer_var}\n"

  {
    inner_var = 200
    <: %"  inside block: inner_var={inner_var}\n"
    <: %"  inside block: outer_var={outer_var}\n"

    # Can modify outer
    outer_var = outer_var + 50
  }

  <: %"  after block: outer_var={outer_var}\n"

  assert(outer_var == 150)
  if outer_var == 150 {
    <: "  PASS: block can modify outer variable\n"
  }
}

function test_nested_blocks() {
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

function test_block_with_control_flow() {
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

function test_block_after_condition() {
  <: "\nTest block after condition:\n"

  # Block after if
  val = 10
  if val > 5 {
    <: "  condition true\n"
  }

  {
    <: "  block after condition\n"
    block_val = val * 2
    <: %"  block_val={block_val}\n"
  }

  assert(val == 10)
  if val == 10 {
    <: "  PASS: block after condition\n"
  }
}

function test_block_sequence() {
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

function test_block_in_function() {
  <: "\nTest block inside function:\n"

  function func_with_block() {
    outer = "func"

    {
      inner = "block"
      <: %"    inside block: {inner}\n"
      <: %"    can access outer: {outer}\n"
    }

    <: %"  outside block: {outer}\n"
    return outer
  }

  result = func_with_block()
  <: %"  function returned: {result}\n"

  <: "  PASS: block in function\n"
}

<: "=== Standalone Block Tests ===\n"
test_basic_block()
test_block_variable_scope()
test_nested_blocks()
test_block_with_control_flow()
test_block_after_condition()
test_block_sequence()
test_block_in_function()
<: "\n=== All Tests Completed ===\n"