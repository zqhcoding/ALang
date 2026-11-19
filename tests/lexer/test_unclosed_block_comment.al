#!al
# Guard: unclosed /* block comment -> clean error at EOF, no crash
# (the first */ closes the comment; an unclosed opener has no closer).
x = 1
/* unclosed comment
y = 2
<: "unreachable"
