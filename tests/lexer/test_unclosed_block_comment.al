#!al
# Guard: unclosed /* block comment -> clean error at EOF, no crash
# (SPEC §1.2.1: "/* 不嵌套，第一个 */ 结束注释" — there is no closer here).
x = 1
/* unclosed comment
y = 2
<: "unreachable"
