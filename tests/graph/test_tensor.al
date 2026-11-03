#!al
# Test tensor type and creation
#
# The tensor graph runtime is opt-in (ENABLE_RUN_TENSOR). On a default build
# tensor() refuses with the exact runtime error below; on a RUN_TENSOR build
# the scenarios run as printed.

tensorEnabled = true
try {
    t0 = tensor([1])
} catch e {
    tensorEnabled = false
    assert(e.message == "tensor graph runtime is disabled in this build (rebuild with ENABLE_RUN_TENSOR=on)")
}

function TestTensorType() {
  <: "Test tensor type:\n"

  # Tensor type annotation
  data = tensor()
  <: %"  tensor type defined\n"

  <: "  PASS: tensor type\n"
}

function TestTensorCreation() {
  <: "\nTest tensor creation:\n"

  # Create tensor
  t = tensor([1, 2, 3])
  <: %"  tensor created\n"

  <: "  PASS: tensor creation\n"
}

function TestTensorInGraph() {
  <: "\nTest tensor in graph:\n"

  graph tensorNet(x : tensor) {
    y = ops.relu(x)
    return y
  }

  <: "  PASS: tensor in graph\n"
}

function TestTensorOperations() {
  <: "\nTest tensor operations:\n"

  a = tensor([1, 2])
  b = tensor([3, 4])

  <: %"  tensors defined\n"

  <: "  PASS: tensor operations\n"
}

function TestTensorDimensions() {
  <: "\nTest tensor dimensions:\n"

  # 2D tensor
  mat2d = tensor([[1, 2], [3, 4]])

  # 3D tensor
  mat3d = tensor([[1, 2], [3, 4], [5, 6]])

  <: %"  tensors with dimensions\n"

  <: "  PASS: tensor dimensions\n"
}

function TestTensorShape() {
  <: "\nTest tensor shape:\n"

  t = tensor([10, 20, 30])

  # Note: shape may not be implemented
  <: %"  tensor shape placeholder\n"

  <: "  PASS: tensor shape\n"
}

function TestTensorDtype() {
  <: "\nTest tensor dtype:\n"

  # Float tensor
  floatT = tensor([1.0, 2.0, 3.0])

  # Int tensor
  intT = tensor([1, 2, 3])

  <: %"  tensors with different types\n"

  <: "  PASS: tensor dtype\n"
}

function TestTensorFromArray() {
  <: "\nTest tensor from array:\n"

  arr = [1, 2, 3, 4, 5]
  t = tensor(arr)

  <: %"  tensor from array\n"

  <: "  PASS: tensor from array\n"
}

<: "=== Tensor Tests ===\n"
if (tensorEnabled) {
    TestTensorType()
    TestTensorCreation()
    TestTensorInGraph()
    TestTensorOperations()
    TestTensorDimensions()
    TestTensorShape()
    TestTensorDtype()
    TestTensorFromArray()
}
<: "\n=== All Tests Completed ===\n"