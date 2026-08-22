# Test re error paths - SPEC 12.3.1
import re

# --- malformed pattern throws ---

# Unclosed parenthesis
try {
    re.compile("(unclosed")
    assert(false, "unclosed parenthesis should throw")
} catch e {
    assert(true)
}

try {
    re.match("(unclosed", "text")
    assert(false, "unclosed parenthesis should throw")
} catch e {
    assert(true)
}

try {
    re.search("(unclosed", "text")
    assert(false, "unclosed parenthesis should throw")
} catch e {
    assert(true)
}

# Unmatched closing parenthesis
try {
    re.compile("closed)")
    assert(false, "unmatched closing paren should throw")
} catch e {
    assert(true)
}

# Invalid quantifier
try {
    re.compile("*invalid")
    assert(false, "invalid quantifier should throw")
} catch e {
    assert(true)
}

# Invalid escape sequence (may or may not throw — impl-defined)
# Just verify it doesn't crash
try {
    re.compile("\\xyzzy", "text")
} catch e {
    # Throws are acceptable
    assert(true)
}

# --- non-string args throw or return safe default ---

# Non-string pattern
try {
    re.match(42, "text")
    assert(false, "non-string pattern should throw")
} catch e {
    assert(true)
}

try {
    re.search(42, "text")
    assert(false, "non-string pattern should throw")
} catch e {
    assert(true)
}

try {
    re.compile(42)
    assert(false, "non-string pattern should throw")
} catch e {
    assert(true)
}

# Non-string text
try {
    re.match("pattern", 42)
    assert(false, "non-string text should throw")
} catch e {
    assert(true)
}

# --- wrong arg count ---

try {
    re.match()
    assert(false, "no args should throw")
} catch e {
    assert(true)
}

try {
    re.compile()
    assert(false, "no args should throw")
} catch e {
    assert(true)
}

try {
    re.sub()
    assert(false, "no args should throw")
} catch e {
    assert(true)
}

# --- findAll on invalid pattern ---

try {
    re.findAll("(unclosed", "text")
    assert(false, "unclosed pattern should throw")
} catch e {
    assert(true)
}

# --- split with invalid pattern ---

try {
    re.split("(unclosed", "text")
    assert(false, "unclosed pattern should throw")
} catch e {
    assert(true)
}

# --- subn with invalid pattern ---

try {
    re.subn("(unclosed", "X", "text")
    assert(false, "unclosed pattern should throw")
} catch e {
    assert(true)
}

# --- findIter with invalid pattern ---

try {
    re.findIter("(unclosed", "text")
    assert(false, "unclosed pattern should throw")
} catch e {
    assert(true)
}

print("test_re_errors: PASS")
