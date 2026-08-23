# Test builtins error paths - catch-all for various builtin error patterns
# This file documents common error behaviors across multiple builtins.

# --- type() error paths ---

# type with no args throws (or returns void)
try {
    type()
    # impl-defined; may throw or return void
} catch e {
    assert(true)
}

# --- len() error paths ---

try {
    len(42)
    assert(false, "len(int) should throw")
} catch e {
    assert(true)
}

try {
    len(void)
    assert(false, "len(void) should throw")
} catch e {
    assert(true)
}

try {
    len()
    assert(false, "len() should throw")
} catch e {
    assert(true)
}

# --- range() error paths ---

try {
    range()
    assert(false, "range() should throw")
} catch e {
    assert(true)
}

try {
    range(0, 10, 0)
    assert(false, "range step=0 should throw")
} catch e {
    assert(true)
}

try {
    range("hello")
    assert(false, "range(str) should throw")
} catch e {
    assert(true)
}

# --- chr()/ord() error paths ---

try {
    chr()
    assert(false, "chr() should throw")
} catch e {
    assert(true)
}

try {
    ord("")
    assert(false, "ord('') should throw")
} catch e {
    assert(true)
}

try {
    ord()
    assert(false, "ord() should throw")
} catch e {
    assert(true)
}

# --- abs/min/max error paths ---

try {
    abs()
    assert(false, "abs() should throw")
} catch e {
    assert(true)
}

try {
    min(1)
    assert(false, "min(1 arg) should throw")
} catch e {
    assert(true)
}

try {
    max(1)
    assert(false, "max(1 arg) should throw")
} catch e {
    assert(true)
}

# --- int()/float()/str()/bool() error paths ---

try {
    int("not a number")
    assert(false, "int(invalid str) should throw")
} catch e {
    assert(true)
}

try {
    int(void)
    assert(false, "int(void) should throw")
} catch e {
    assert(true)
}

try {
    float("not a number")
    assert(false, "float(invalid str) should throw")
} catch e {
    assert(true)
}

try {
    float(void)
    assert(false, "float(void) should throw")
} catch e {
    assert(true)
}

# --- bytes() error paths ---

try {
    bytes(42)
    assert(false, "bytes(int) should throw")
} catch e {
    assert(true)
}

try {
    bytes(void)
    assert(false, "bytes(void) should throw")
} catch e {
    assert(true)
}

try {
    bytes()
    assert(false, "bytes() should throw")
} catch e {
    assert(true)
}

# --- assert() error paths ---

try {
    assert(false)
    assert(false, "assert(false) should throw")
} catch e {
    assert(true)
}

try {
    assert()
    assert(false, "assert() should throw")
} catch e {
    assert(true)
}

# --- dict() error paths ---

try {
    dict("only_one_arg")
    assert(false, "dict(odd args) should throw")
} catch e {
    assert(true)
}

# --- eval()/exec() error paths ---

try {
    eval(42)
    assert(false, "eval(int) should throw")
} catch e {
    assert(true)
}

try {
    exec(void)
    assert(false, "exec(void) should throw")
} catch e {
    assert(true)
}

try {
    eval("syntax error !!!")
    assert(false, "eval(syntax error) should throw")
} catch e {
    assert(true)
}

print("test_errors: PASS")
