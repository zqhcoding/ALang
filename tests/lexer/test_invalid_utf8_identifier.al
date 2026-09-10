#!al
# Guard: invalid UTF-8 in identifier position must be rejected
# with an explicit diagnostic, never silently consumed into a name.
# The bytes below are a lone continuation byte (0x80) glued to an ASCII
# identifier: MatchName stops there (not XID_Continue) and the lexer
# fallback reports the invalid sequence instead of terminal mojibake.

var = 1
var€ = 2
<: "unreachable"
