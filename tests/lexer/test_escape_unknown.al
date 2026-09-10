#!al
# Guard (pins current behavior): unknown escape sequences are
# rejected by UnescapeString (lang/c/lexer/lexer.cc:704-712 default case).
# Only the 11 SPEC §16.1.4 escapes + \xNN are supported; \u/\U/octal are not.
x = "a\qb"
<: "unreachable"
