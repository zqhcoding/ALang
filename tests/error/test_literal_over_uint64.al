#!al
# A decimal literal beyond the uint64 range (stoull's limit) cannot be
# wrapped into int64 — it must be a compile error with a source-position
# diagnostic, not a silent abort with no message. Values within uint64 but
# outside int64 wrap silently (documented two's-complement semantics).
big = 99999999999999999999
<: big
