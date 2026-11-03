#!al
# SPEC 15.2/SPEC 15.4: tensor() creates a tensor from a list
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

    # Create tensor from list of floats
    t2 = tensor([1.5, 2.5, 3.5])
    assert(t2 != void)

    # Create tensor from 2D list
    t3 = tensor([[1, 2], [3, 4]])
    assert(t3 != void)

    # Create tensor from single-element list
    t4 = tensor([42])
    assert(t4 != void)

    # Type is "tensor" or "object"
    assert(type(t1).name == "tensor" || type(t1).name == "object")

    # Type mismatch: tensor with non-list arg (impl-defined)
    try {
        tensor(42)
    } catch e {
        assert(true)
    }

    try {
        tensor("hello")
    } catch e {
        assert(true)
    }

    try {
        tensor(void)
    } catch e {
        assert(true)
    }

    # No args
    try {
        tensor()
    } catch e {
        assert(true)
    }
}
