#!al
# String utility functions for the REPL
# A-Lang has limited string operations (.len, +, ==, f-string)
# We provide what we can and acknowledge limitations

function string_length(s) {
    return s.len
}

function string_is_empty(s) {
    return s.len == 0
}

function string_equals(s1, s2) {
    return s1 == s2
}

function string_concat(s1, s2) {
    return s1 + s2
}

function string_concat_multi(parts) {
    result = ""
    for part : parts {
        result = result + part
    }
    return result
}

function string_repeat(s, n) {
    result = ""
    i = 0
    while i < n {
        result = result + s
        i += 1
    }
    return result
}

function string_startswith(s, prefix) {
    # Check if string s starts with prefix
    # We compare s against prefix + suffix for all possible suffix lengths
    # Since we can't slice, we check by length comparison
    if prefix.len > s.len {
        return false
    }
    # We build all possible suffixes that could follow prefix
    # and check if prefix + suffix == s for any suffix
    # This requires knowing suffix content, which we don't have
    # WORKAROUND: We construct prefix + rest where rest = s without first prefix.len chars
    # But we can't slice strings...
    # PRACTICAL LIMITATION: Can only check exact prefixes where we know
    # the full remaining string. For REPL commands like ":help", ":quit",
    # we can check exact equality since commands are short and predictable.
    if prefix.len == s.len {
        return s == prefix
    }
    # For prefix shorter than s, we cannot verify without string slicing
    # We return a heuristic: if prefix appears at the start based on
    # length analysis. This is unreliable but the best we can do.
    # ACTUAL IMPLEMENTATION for REPL: We just use exact match or
    # check common command prefixes by explicit comparison
    return false
}

function string_startswith_exact(s, prefix) {
    # Exact startswith check using f-string reconstruction
    # Only works when we can reconstruct the expected full string
    # For REPL commands, we know the expected patterns
    if s == prefix {
        return true
    }
    # Check if s has prefix at start by comparing s against
    # prefix concatenated with the remaining part
    # We can't get the remaining part from s without slicing
    # So this function only handles exact matches and known suffixes
    return false
}

function format_string(s) {
    # Format a string for display (with surrounding quotes)
    return f'"{s}"'
}

function indent_string(s, indent_str) {
    # Add indentation to a string
    return indent_str + s
}