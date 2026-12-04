#!al
# Guard: the array module keeps IEEE semantics and the SPEC contracts.
# matmul propagates NaN through zero factors, inverse/det judge singularity
# at exact zero (small-scale matrices stay invertible), shape and argument
# types are validated instead of silently degraded, linspace's count error
# is a ValueError, reshape needs both dimensions, and max/min propagate NaN.
import array

failures = ""

# Arm 1: matmul propagates 0 * NaN.
r = array.ndarray([[0.0, 1.0]]).matmul(array.ndarray([[float("nan")], [2.0]]))
v = r.toList()[0][0]
if v == v {
    failures += "matmul zero factor swallowed NaN; got: " + str(v) + "; "
}

# Arm 2: small-scale matrices are not judged singular.
m = array.ndarray([[1e-20, 0.0], [0.0, 1e-20]])
d = m.det()
if d == 0.0 {
    failures += "det zeroed a 1e-20-scale invertible matrix; "
}
inv = m.inverse()
if inv.toList()[0][0] != 1e20 {
    failures += "inverse of a 1e-20-scale matrix broke; got: " + str(inv.toList()[0][0]) + "; "
}

# Arm 3: full validates its shape argument.
raised = false
try {
    array.full([2.5, 3], 1.0)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "full silently dropped a non-int shape element; "
}
raised = false
try {
    array.full({"a": 1}, 1.0)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "full accepted a dict shape; "
}

# Arm 4: 1D set takes exactly (index, value).
x = array.ndarray([1.0, 2.0])
raised = false
try {
    x.set(0, 1, 9)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "1D set accepted (i, j, val) and dropped val; "
}

# Arm 5: linspace count error is a ValueError.
raised = false
try {
    array.linspace(0, 1, 0)
} catch e : ValueError {
    raised = true
}
if !raised {
    failures += "linspace num<1 raised the wrong error class; "
}

# Arm 6: ndarray rejects non-list arguments with TypeError.
for bad : ["dict", "str"] {
    raised = false
    try {
        if bad == "dict" {
            array.ndarray({"a": 1})
        } else {
            array.ndarray("abc")
        }
    } catch e : TypeError {
        raised = true
    }
    if !raised {
        failures += "ndarray accepted a non-list argument: " + bad + "; "
    }
}

# Arm 7: reshape needs both dimensions.
y = array.ndarray([1.0, 2.0, 3.0, 4.0])
raised = false
try {
    y.reshape(2)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "single-arg reshape inferred the column count; "
}
if y.reshape(2, 2).toList()[1][0] != 3.0 {
    failures += "two-arg reshape broke; "
}

# Arm 8: max/min propagate NaN.
z = array.ndarray([1.0, float("nan"), 3.0])
if z.max() == z.max() {
    failures += "max did not propagate NaN; "
}
if z.min() == z.min() {
    failures += "min did not propagate NaN; "
}

assert(failures == "", failures)
<: "test_array_semantics_family: PASS"
