#!al
# Guard (pins current behavior): unknown escape sequences are
# rejected by UnescapeLiteral (lang/c/lexer/lexer.cc default case).
# string escapes + \xNN/\u/\U/octal/\e are supported; \q, \8, \9 etc.
# are not.
x = "a\qb"
<: "unreachable"
