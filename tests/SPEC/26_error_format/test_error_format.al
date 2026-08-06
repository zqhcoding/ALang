#!al
# §26: Error Message Format
# Validates error catching and Exception attribute access

# 1. RuntimeError is catchable
try {
    x = 10 / 0
} catch e {
    assert(e.message != "")
    assert(e.filename != "")
    assert(e.lineno > 0)
}

# 2. throw string is catchable, preserves type
try {
    throw "my error"
} catch e {
    assert(e == "my error")
}

# 3. throw int is catchable, preserves type
try {
    throw 42
} catch e {
    assert(e == 42)
}

# 4. throw Exception has full attributes
try {
    throw Exception("custom error")
} catch e {
    assert(type(e).name == "exception")
    assert(e.message == "custom error")
    assert(e.filename != "")
    assert(e.lineno > 0)
}

# 5. bare throw re-raises current exception
function ReThrow() {
    try {
        throw "original"
    } catch e {
        throw  # re-throw
    }
}
try {
    ReThrow()
} catch e {
    assert(e == "original")
}

# 6. finally always runs
finallyRan = false
try {
    x = 1
} finally {
    finallyRan = true
}
assert(finallyRan == true)

# 7. type-specific catch (catch e : str)
try {
    throw "string error"
} catch e : str {
    assert(e == "string error")
}

<: "PASS: §26 error format and exceptions\n"
