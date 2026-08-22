# Test array error paths - SPEC 12.3.5
import array

# --- ndarray construction errors ---

# Non-rectangular 2D input throws
try {
    array.ndarray([[1, 2], [3]])
    assert(false, "non-rectangular 2D should throw")
} catch e {
    assert(true)
}

# Non-numeric 2D element throws
try {
    array.ndarray([[1, "a"], [2, 3]])
    assert(false, "non-numeric 2D element should throw")
} catch e {
    assert(true)
}

# Non-numeric 1D element throws
try {
    array.ndarray([1, "a", 3])
    assert(false, "non-numeric 1D element should throw")
} catch e {
    assert(true)
}

# Empty list (1D)
try {
    array.ndarray([])
    assert(false, "empty 1D list should throw")
} catch e {
    assert(true)
}

# Empty 2D
try {
    array.ndarray([[]])
    assert(false, "empty 2D list should throw")
} catch e {
    assert(true)
}

# Non-list arg
try {
    array.ndarray(42)
    assert(false, "non-list arg should throw")
} catch e {
    assert(true)
}

try {
    array.ndarray("hello")
    assert(false, "non-list arg should throw")
} catch e {
    assert(true)
}

# --- zeros/ones/eye errors ---

# Invalid dims (zero)
try {
    array.zeros(0, 3)
    assert(false, "zeros(0, 3) should throw")
} catch e {
    assert(true)
}

try {
    array.zeros(0)
    assert(false, "zeros(0) should throw")
} catch e {
    assert(true)
}

try {
    array.ones(0, 0)
    assert(false, "ones(0, 0) should throw")
} catch e {
    assert(true)
}

try {
    array.eye(0)
    assert(false, "eye(0) should throw")
} catch e {
    assert(true)
}

# Negative dims
try {
    array.zeros(-1, 3)
    assert(false, "zeros(-1, 3) should throw")
} catch e {
    assert(true)
}

try {
    array.eye(-1)
    assert(false, "eye(-1) should throw")
} catch e {
    assert(true)
}

# --- arange errors ---

# step = 0
try {
    array.arange(0, 10, 0)
    assert(false, "arange step 0 should throw")
} catch e {
    assert(true)
}

# --- matmul errors ---

# Inner dim mismatch
try {
    a = array.ndarray([[1, 2, 3], [4, 5, 6]])
    b = array.ndarray([[1, 2], [3, 4]])
    a.matmul(b)
    assert(false, "matmul inner dim mismatch should throw")
} catch e {
    assert(true)
}

# --- inverse errors ---

# Singular matrix
try {
    sing = array.ndarray([[1, 2], [2, 4]])
    sing.inverse()
    assert(false, "singular inverse should throw")
} catch e {
    assert(true)
}

# Non-square inverse (if supported, should throw; if not supported, may not error)
try {
    nsq = array.ndarray([[1, 2, 3], [4, 5, 6]])
    nsq.inverse()
    assert(false, "non-square inverse should throw")
} catch e {
    assert(true)
}

# --- reshape errors ---

# Size mismatch
try {
    array.arange(4).reshape(2, 3)
    assert(false, "reshape size mismatch should throw")
} catch e {
    assert(true)
}

# Both dims -1 (ambiguous)
try {
    array.arange(6).reshape(-1, -1)
    assert(false, "reshape(-1, -1) should throw")
} catch e {
    assert(true)
}

# Zero or negative dim
try {
    array.arange(6).reshape(0, 6)
    assert(false, "reshape(0, 6) should throw")
} catch e {
    assert(true)
}

# --- add/sub/mul/div errors ---

# Shape mismatch
m = array.ndarray([[1, 2], [3, 4]])
mismatch = array.ndarray([[1, 2, 3], [4, 5, 6], [7, 8, 9]])
try {
    m.add(mismatch)
    assert(false, "add shape mismatch should throw")
} catch e {
    assert(true)
}

try {
    m.sub(mismatch)
    assert(false, "sub shape mismatch should throw")
} catch e {
    assert(true)
}

try {
    m.mul(mismatch)
    assert(false, "mul shape mismatch should throw")
} catch e {
    assert(true)
}

try {
    m.div(mismatch)
    assert(false, "div shape mismatch should throw")
} catch e {
    assert(true)
}

# Non-numeric arg to add/sub/mul/div (string)
try {
    m.add("hello")
    assert(false, "add non-numeric should throw")
} catch e {
    assert(true)
}

try {
    m.mul("hello")
    assert(false, "mul non-numeric should throw")
} catch e {
    assert(true)
}

print("test_array_errors: PASS")
