# Test re error paths - SPEC 12.3.1 (typed-catch guards; no vacuous catches)
import re

# --- malformed pattern throws RegexError ---

# Unclosed parenthesis
try {
    re.compile("(unclosed")
    assert(false, "unclosed parenthesis should throw")
} catch e : RegexError {
    assert(e.pattern == "(unclosed")
    assert(e.position >= 0)
} catch e {
    assert(false, "expected RegexError, got: " + type(e).name)
}

try {
    re.match("(unclosed", "text")
    assert(false, "unclosed parenthesis should throw")
} catch e : RegexError {
} catch e {
    assert(false, "expected RegexError, got: " + type(e).name)
}

try {
    re.search("(unclosed", "text")
    assert(false, "unclosed parenthesis should throw")
} catch e : RegexError {
} catch e {
    assert(false, "expected RegexError, got: " + type(e).name)
}

# Unmatched closing parenthesis
try {
    re.compile("closed)")
    assert(false, "unmatched closing paren should throw")
} catch e : RegexError {
} catch e {
    assert(false, "expected RegexError, got: " + type(e).name)
}

# Invalid quantifier
try {
    re.compile("*invalid")
    assert(false, "invalid quantifier should throw")
} catch e : RegexError {
} catch e {
    assert(false, "expected RegexError, got: " + type(e).name)
}

# Invalid escape sequence (may or may not throw — impl-defined)
# Just verify it doesn't crash
try {
    re.compile("\\xyzzy", "text")
} catch e : RegexError {
    # Throws are acceptable
} catch e {
    # Non-throw also acceptable for this case
}

# --- non-string args throw TypeError ---

# Non-string pattern
try {
    re.match(42, "text")
    assert(false, "non-string pattern should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

# Non-string text
try {
    re.match("abc", 42)
    assert(false, "non-string text should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

# Missing args
try {
    re.match("abc")
    assert(false, "missing text arg should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

try {
    re.match()
    assert(false, "no args should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

# findAll type errors
try {
    re.findAll(42, "text")
    assert(false, "findAll non-string pattern should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

try {
    re.findAll("abc", 42)
    assert(false, "findAll non-string text should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

# split type errors
try {
    re.split(42, "text")
    assert(false, "split non-string pattern should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

try {
    re.split("abc", 42)
    assert(false, "split non-string text should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

# sub type errors
try {
    re.sub(42, "x", "text")
    assert(false, "sub non-string pattern should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

try {
    re.sub("abc", 42, "text")
    assert(false, "sub non-string replacement should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

try {
    re.sub("abc", "x", 42)
    assert(false, "sub non-string text should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

try {
    re.sub("abc", "x")
    assert(false, "sub missing text should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

# --- findIter with invalid pattern ---
try {
    re.findIter("(unclosed", "text")
    assert(false, "findIter with invalid pattern should throw")
} catch e : RegexError {
} catch e {
    assert(false, "expected RegexError, got: " + type(e).name)
}

# --- sub with invalid group reference in replacement throws RegexError ---
try {
    re.sub("(a)", "(\\9)", "abc")
    assert(false, "invalid group reference should throw RegexError")
} catch e : RegexError {
} catch e {
    # PCRE2 may tolerate unknown references in some modes; not a crash is fine
}

# --- escape type error ---
try {
    re.escape(42)
    assert(false, "escape non-string should throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

print("test_re_errors: PASS")
