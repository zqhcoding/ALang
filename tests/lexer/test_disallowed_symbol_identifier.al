#!al
# Guard: a valid UTF-8 character that is NOT an identifier
# character (© U+00A9, category So) after a keyword prefix must not be
# absorbed into the name: "if" stays a keyword and the lexer reports the
# offending character with its codepoint (hex bytes + U+ form).

if© = 1
<: "unreachable"
