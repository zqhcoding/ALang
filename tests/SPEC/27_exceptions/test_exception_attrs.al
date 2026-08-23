#!al
# SPEC §27.4: Exception object attributes
# Exception objects expose: message, filename, lineno, colStart, colLen
# Note: only RuntimeError (thrown by VM) produces an Exception object.
# throw "string" produces a string-typed exception (no .message attr).

# RuntimeError from division by zero produces an Exception object
try {
    x = 1 / 0
} catch e {
    # e may be a string ("div by zero") or an Exception object
    # Per SPEC §27.4, RuntimeError should expose all 5 attributes
    # If e is a string, attributes won't be accessible
    # Try .message first; if it fails, e is a string
    try {
        m = e.message
        assert(m != void)
        assert(type(m).name == "str")

        # .filename is the source file path
        f = e.filename
        assert(f != void)
        assert(type(f).name == "str")
        assert(f.len > 0)

        # .lineno is the line number
        ln = e.lineno
        assert(ln != void)
        assert(type(ln).name == "int")
        assert(ln > 0)

        # .colStart is the column offset
        cs = e.colStart
        assert(cs != void)
        assert(type(cs).name == "int")
        assert(cs >= 0)

        # .colLen is the span length
        cl = e.colLen
        assert(cl != void)
        assert(type(cl).name == "int")
        assert(cl >= 0)
    } catch attr_err {
        # e is a string-typed exception (impl-defined)
        # Per SPEC §27.4, RuntimeError should have these attrs; if not, kept red
        assert(false, "RuntimeError should expose .message/.filename/.lineno/.colStart/.colLen per SPEC §27.4")
    }
}

# Try with assert(false) — another RuntimeError source
try {
    assert(false, "intentional error")
} catch e2 {
    try {
        m2 = e2.message
        assert(m2 != void)
        assert(e2.filename != void)
        assert(e2.lineno != void)
    } catch attr_err2 {
        assert(false, "RuntimeError from assert(false) should expose attrs per SPEC")
    }
}

# Throw a string — e is the string itself (no .message attr)
try {
    throw "string exception"
} catch e3 {
    # e3 is the string "string exception"
    assert(type(e3).name == "str" || e3.message != void)
}
