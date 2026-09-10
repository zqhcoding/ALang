#!al
# Guard: "1_000" -- the numeric-separator typo -- must be
# rejected at lex time with a guiding message, not lexed as int 1 +
# identifier "_000" and explode later as a misleading runtime NameError
# ("not defined symbol: '_000'"). SPEC §2.1/§16.11: numeric literals have no
# separators (message-quality precedent).

x = 1_000
<: "unreachable"
