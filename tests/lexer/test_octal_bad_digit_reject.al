#!al
# Guard (spec 2.1): an octal literal with an out-of-base digit ("0o18") is a
# malformed literal spanning the whole glued tail, never a truncated value.
x = 0o18
<: "unreachable"
