#!al
# Guard: unclosed paren in an expression — clean parse error, no crash.
x = (1 + 2
<: "unreachable"
