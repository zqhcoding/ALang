#!al
# Guard: decimal literals with leading zeros are a compile error
# ("decimal literals have no octal form").
x = 007
<: "unreachable"
