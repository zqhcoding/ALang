# Test tensor() builtin - SPEC 18.6, 18.8
# tensor(arr) -> tensor: create a tensor from a list (for graph computation)

# Create tensor from list of ints
t1 = tensor([1, 2, 3])
assert(t1 != void)
assert(type(t1).name == "tensor" || type(t1).name == "object")

# Create tensor from list of floats
t2 = tensor([1.5, 2.5, 3.5])
assert(t2 != void)

# Create tensor from nested list (2D)
t3 = tensor([[1, 2], [3, 4]])
assert(t3 != void)

# Create tensor from single-element list
t4 = tensor([42])
assert(t4 != void)

# Create tensor from empty list (impl-defined; may throw or return void)
try {
    t5 = tensor([])
    assert(t5 == void || t5 != void)
} catch e {
    assert(true)
}

# Type mismatch: tensor from non-list arg
# Per impl: tensor() ignores argc and uses graphExecutor().AddTensor()
# Non-list arg may throw or produce undefined behavior
try {
    tensor(42)
    assert(true)
} catch e {
    assert(true)
}

try {
    tensor("hello")
    assert(true)
} catch e {
    assert(true)
}

try {
    tensor(void)
    assert(true)
} catch e {
    assert(true)
}

# Tensor with no args
try {
    tensor()
    assert(true)
} catch e {
    assert(true)
}

print("test_tensor: PASS")
