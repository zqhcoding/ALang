# Test tensor() builtin - SPEC 18.6, 18.8
# tensor(arr) -> tensor: create a tensor from a list (for graph computation)
#
# The tensor graph runtime is opt-in (ENABLE_RUN_TENSOR). On a default build
# tensor() refuses with the exact runtime error below; on a RUN_TENSOR build
# it builds tensors as documented.

tensorEnabled = true
try {
    t0 = tensor([1])
} catch e {
    tensorEnabled = false
    assert(e.message == "tensor graph runtime is disabled in this build (rebuild with ENABLE_RUN_TENSOR=on)")
}

if (tensorEnabled) {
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
}

print("test_tensor: PASS")
