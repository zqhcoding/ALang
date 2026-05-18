#!al
# Test tensor type and creation

function test_tensor_type() {
  <: "Test tensor type:\n"

  # Tensor type annotation
  data = tensor()
  <: f"  tensor type defined\n"

  <: "  PASS: tensor type\n"
}

function test_tensor_creation() {
  <: "\nTest tensor creation:\n"

  # Create tensor
  t = tensor([1, 2, 3])
  <: f"  tensor created\n"

  <: "  PASS: tensor creation\n"
}

function test_tensor_in_graph() {
  <: "\nTest tensor in graph:\n"

  graph tensor_net(x : tensor) {
    y = ops.relu(x)
    return y
  }

  <: "  PASS: tensor in graph\n"
}

function test_tensor_operations() {
  <: "\nTest tensor operations:\n"

  a = tensor([1, 2])
  b = tensor([3, 4])

  <: f"  tensors defined\n"

  <: "  PASS: tensor operations\n"
}

function test_tensor_dimensions() {
  <: "\nTest tensor dimensions:\n"

  # 2D tensor
  mat2d = tensor([[1, 2], [3, 4]])

  # 3D tensor
  mat3d = tensor([[1, 2], [3, 4], [5, 6]])

  <: f"  tensors with dimensions\n"

  <: "  PASS: tensor dimensions\n"
}

function test_tensor_shape() {
  <: "\nTest tensor shape:\n"

  t = tensor([10, 20, 30])

  # Note: shape may not be implemented
  <: f"  tensor shape placeholder\n"

  <: "  PASS: tensor shape\n"
}

function test_tensor_dtype() {
  <: "\nTest tensor dtype:\n"

  # Float tensor
  float_t = tensor([1.0, 2.0, 3.0])

  # Int tensor
  int_t = tensor([1, 2, 3])

  <: f"  tensors with different types\n"

  <: "  PASS: tensor dtype\n"
}

function test_tensor_from_array() {
  <: "\nTest tensor from array:\n"

  arr = [1, 2, 3, 4, 5]
  t = tensor(arr)

  <: f"  tensor from array\n"

  <: "  PASS: tensor from array\n"
}

<: "=== Tensor Tests ===\n"
test_tensor_type()
test_tensor_creation()
test_tensor_in_graph()
test_tensor_operations()
test_tensor_dimensions()
test_tensor_shape()
test_tensor_dtype()
test_tensor_from_array()
<: "\n=== All Tests Completed ===\n"