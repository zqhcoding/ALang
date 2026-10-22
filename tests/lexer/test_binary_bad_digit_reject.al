#!al
# Guard (spec 2.1): a binary literal with out-of-base digits ("0b129") is a
# malformed literal spanning the whole glued tail, never a truncated value.
x = 0b129
<: "unreachable"
