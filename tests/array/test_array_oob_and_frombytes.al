#!al
# Guard: ndarray bounds and fromBytes contracts. Out-of-range reads and
# stores raise ValueError naming the operation (not IndexError like the
# builtin list), with the same rule for negative indexes, the size index,
# and huge offsets; row and col follow the same bound rule; the arity of
# at/set/row/col is pinned to the array dimension; for-in over an ndarray
# is refused (iterate toList() instead); two arrays with equal values
# compare unequal (reference identity); fromBytes decodes little-endian
# float64 pairs including NUL-filled bytes, accepts an empty buffer as a
# size-zero array, rejects a length that is not a multiple of 8, rejects
# any explicit dtype other than "float64", treats a non-string dtype as
# the default, and rejects non-bytes data.
import array

failures = ""

# Arm 1: 1D out-of-range matrix for at and set.
a = array.ndarray([1.0, 2.0, 3.0])
for bad : [-1, 3, 999999999999] {
    raised = false
    try {
        a.at(bad)
    } catch e : ValueError {
        raised = str(e).contains("out of range")
    }
    if !raised {
        failures += "at(" + str(bad) + ") must raise the range ValueError; "
    }
    raised = false
    try {
        a.set(bad, 1.0)
    } catch e : ValueError {
        raised = str(e).contains("out of range")
    }
    if !raised {
        failures += "set(" + str(bad) + ") must raise the range ValueError; "
    }
}

# Arm 2: 2D out-of-range matrix for at, set, row, col.
m = array.zeros(2, 2)
for bad : [-1, 2, 999999999999] {
    raised = false
    try {
        m.at(bad, 0)
    } catch e : ValueError {
        raised = str(e).contains("out of range")
    }
    if !raised {
        failures += "2D at row " + str(bad) + " must raise the range ValueError; "
    }
    raised = false
    try {
        m.at(0, bad)
    } catch e : ValueError {
        raised = str(e).contains("out of range")
    }
    if !raised {
        failures += "2D at col " + str(bad) + " must raise the range ValueError; "
    }
    raised = false
    try {
        m.row(bad)
    } catch e : ValueError {
        raised = str(e).contains("out of range")
    }
    if !raised {
        failures += "row(" + str(bad) + ") must raise the range ValueError; "
    }
    raised = false
    try {
        m.col(bad)
    } catch e : ValueError {
        raised = str(e).contains("out of range")
    }
    if !raised {
        failures += "col(" + str(bad) + ") must raise the range ValueError; "
    }
}

# Arm 3: arity follows the dimension.
raised = false
try {
    m.at(0)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "2D at with one argument must raise TypeError; "
}
raised = false
try {
    a.set(0, 1, 2.0)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "1D set with three arguments must raise TypeError; "
}
raised = false
try {
    a.row(0)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "row on a 1D array must raise TypeError; "
}

# Arm 4: for-in over an ndarray is refused.
raised = false
try {
    for x : a {
        break
    }
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "for-in over an ndarray must raise TypeError; "
}

# Arm 5: equality is reference identity.
b1 = array.ndarray([1.0, 2.0])
b2 = array.ndarray([1.0, 2.0])
if b1 == b2 {
    failures += "two equal-value arrays must compare unequal (identity); "
}
if b1 != b1 {
    failures += "an array must compare equal to itself; "
}

# Arm 6: fromBytes decodes little-endian float64.
# 1.5 is 0x3FF8000000000000 -> LE bytes 00 00 00 00 00 00 f8 3f.
fa = array.fromBytes(b"\x00\x00\x00\x00\x00\x00\xf8\x3f")
if fa.size != 1 || fa.at(0) != 1.5 {
    failures += "fromBytes float64 decode broke; "
}
nul = array.fromBytes(b"\x00\x00\x00\x00\x00\x00\x00\x00")
if nul.size != 1 || nul.at(0) != 0.0 {
    failures += "fromBytes NUL-filled bytes must decode to 0.0; "
}
empty = array.fromBytes(b"")
if empty.size != 0 {
    failures += "fromBytes of an empty buffer must yield a size-zero array; "
}

# Arm 7: fromBytes rejections.
raised = false
try {
    array.fromBytes(b"\x00\x00\x00\x00")
} catch e : ValueError {
    raised = str(e).contains("multiple of 8")
}
if !raised {
    failures += "fromBytes non-multiple-of-8 length must raise ValueError; "
}
raised = false
try {
    array.fromBytes(b"\x00\x00\x00\x00\x00\x00\x00\x00", "int64")
} catch e : ValueError {
    raised = str(e).contains("float64")
}
if !raised {
    failures += "fromBytes wrong dtype must raise ValueError; "
}
nonStr = array.fromBytes(b"\x00\x00\x00\x00\x00\x00\xf8\x3f", 7)
if nonStr.size != 1 || nonStr.at(0) != 1.5 {
    failures += "fromBytes non-string dtype must fall back to float64; "
}
raised = false
try {
    array.fromBytes("notbytes")
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "fromBytes non-bytes data must raise TypeError; "
}

assert(failures == "", failures)
<: "test_array_oob_and_frombytes: PASS"
