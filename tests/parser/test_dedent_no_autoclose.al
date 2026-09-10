#!al
# Guard (SPEC §17.2): a dedent does NOT close a `{` block — indentation is
# not a block delimiter in ALang. The unclosed if-body therefore hits the
# "expected '}'" parser error instead of silently absorbing the rest of the
# file. (The phony-`}` indent mechanism in the lexer only triggers after
# `:` separators, not `{`.)
x = 0
if true {
    x = 1
y = 2
<: "unreachable"
