#!al
# Guard: a float literal may not start with a bare dot (SPEC §2.2 shows only
# digit-led forms). Current implementation rejects with a vague lexer message
# ("can not handle token: [Separator: .]") — message quality noted in the
# reviews/stage3_report.md.
x = .5
<: "unreachable"
